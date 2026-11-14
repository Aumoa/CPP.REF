using System.Collections.Immutable;
using BuildTool.Rules;

namespace BuildTool.ProjectModel;

internal sealed record EvaluatedModule(
    ModuleDefinition Definition, string Directory, string RulesPath,
    ImmutableArray<string> Sources, ImmutableArray<string> Headers,
    ImmutableArray<string> PublicIncludes, ImmutableArray<string> PrivateIncludes)
{
    public string Id => Definition.Id;
    public IEnumerable<string> Dependencies => Definition.PublicDependencies.Concat(Definition.PrivateDependencies);
}

internal sealed record EvaluatedConfiguration(BuildConfiguration Name, ImmutableDictionary<string, EvaluatedModule> Modules);

internal sealed record EvaluatedProject(
    string Root, Manifest Manifest, TargetDefinition Target, string Platform, string Architecture,
    ImmutableArray<EvaluatedConfiguration> Configurations, ImmutableArray<string> Tools)
{
    public static EvaluatedProject Load(string path, string targetName, string platform, string architecture)
    {
        if (platform != "Windows" || architecture != "x64")
        {
            throw new InvalidOperationException("Visual Studio generation currently supports only --platform Windows --architecture x64.");
        }

        var root = Path.GetDirectoryName(path)!;
        var manifest = Manifest.Load(path);
        var target = manifest.Targets.SingleOrDefault(t => t.Name == targetName)
            ?? throw new InvalidOperationException($"Unknown target '{targetName}'. Available: {string.Join(", ", manifest.Targets.Select(t => t.Name))}");
        var tools = manifest.Tools.Select(p => Manifest.InputPath(root, p)).ToImmutableArray();
        foreach (var tool in tools)
        {
            var relative = Path.GetRelativePath(root, tool).Replace('\\', '/');
            if (!relative.StartsWith("Source/Tools/", StringComparison.Ordinal) || !tool.EndsWith(".csproj") || !File.Exists(tool))
            {
                throw new InvalidOperationException($"Tool must be an existing authored Source/Tools/**/*.csproj: {tool}");
            }
        }

        if (tools.Distinct(StringComparer.OrdinalIgnoreCase).Count() != tools.Length)
        {
            throw new InvalidOperationException("Duplicate tool project paths.");
        }

        var assembly = RuleCompiler.Compile(root, manifest);
        var configurations = ImmutableArray.CreateBuilder<EvaluatedConfiguration>();
        foreach (var configuration in Enum.GetValues<BuildConfiguration>())
        {
            var all = new Dictionary<string, EvaluatedModule>(StringComparer.OrdinalIgnoreCase);
            foreach (var registration in manifest.Modules)
            {
                var directory = Path.GetDirectoryName(Manifest.InputPath(root, registration.Rules))!;
                var type = assembly.GetType(registration.Type, throwOnError: true)!;
                if (type.IsAbstract || !typeof(ModuleRules).IsAssignableFrom(type))
                {
                    throw new InvalidOperationException($"Rule type '{registration.Type}' must be a concrete ModuleRules class.");
                }

                var rule = (ModuleRules)Activator.CreateInstance(type)!;
                var definition = rule.Evaluate(new(root, directory, target.Name, platform, architecture, configuration))
                    ?? throw new InvalidOperationException($"Rule '{registration.Type}' returned null.");
                Manifest.ValidateName(definition.Id);
                if (!Enum.IsDefined(definition.Role))
                {
                    throw new InvalidOperationException($"Invalid role in {definition.Id}.");
                }

                if (definition.GenerateBindings)
                {
                    throw new InvalidOperationException($"{definition.Id} requests bindings, but binding generation is not implemented.");
                }

                foreach (var values in new[]
                {
                    definition.PublicDependencies,
                    definition.PrivateDependencies,
                    definition.PublicDefinitions,
                    definition.PrivateDefinitions,
                })
                {
                    if (values.IsDefault || values.Any(string.IsNullOrWhiteSpace))
                    {
                        throw new InvalidOperationException($"{definition.Id} contains an invalid rule collection.");
                    }
                }

                foreach (var dependency in definition.PublicDependencies.Concat(definition.PrivateDependencies))
                {
                    Manifest.ValidateName(dependency);
                }

                var publicIncludes = ResolveDirectories(root, directory, definition.PublicIncludeDirectories);
                var privateIncludes = ResolveDirectories(root, directory, definition.PrivateIncludeDirectories);
                var sourceDirs = ResolveDirectories(root, directory, definition.SourceDirectories);
                var sources = Files(sourceDirs, [".cpp", ".cc", ".cxx"]);
                var headers = Files(publicIncludes.Concat(privateIncludes).Concat(sourceDirs), [".h", ".hpp", ".inl"]);
                if (sources.Length == 0)
                {
                    throw new InvalidOperationException($"{definition.Id} has no C++ sources; header-only modules are not supported yet.");
                }

                if (!all.TryAdd(
                    definition.Id,
                    new(definition, directory, Manifest.InputPath(root, registration.Rules),
                        sources, headers, publicIncludes, privateIncludes)))
                {
                    throw new InvalidOperationException($"Duplicate module ID: {definition.Id}");
                }
            }

            // Validate the entire registered graph, including unused modules.
            var visited = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            var active = new HashSet<string>(StringComparer.OrdinalIgnoreCase);

            void Visit(string id)
            {
                if (!all.TryGetValue(id, out var module))
                {
                    throw new InvalidOperationException($"Unknown module dependency or target entry: {id}");
                }

                if (active.Contains(id))
                {
                    throw new InvalidOperationException($"Module dependency cycle at {id}.");
                }

                if (!visited.Add(id))
                {
                    return;
                }

                active.Add(id);
                foreach (var dependency in module.Dependencies)
                {
                    if (!all.TryGetValue(dependency, out var other))
                    {
                        throw new InvalidOperationException($"{id}: unknown dependency {dependency}.");
                    }

                    if (module.Definition.Role == ModuleRole.Runtime && other.Definition.Role == ModuleRole.Editor)
                    {
                        throw new InvalidOperationException($"Runtime module {id} cannot depend on Editor module {dependency}.");
                    }

                    Visit(dependency);
                }

                active.Remove(id);
            }

            foreach (var id in all.Keys)
            {
                Visit(id);
            }

            foreach (var runtime in all.Values.Where(m => m.Definition.Role == ModuleRole.Runtime))
            {
                var reachable = new HashSet<string>(StringComparer.OrdinalIgnoreCase);

                void CheckRole(string id)
                {
                    if (!reachable.Add(id))
                    {
                        return;
                    }

                    var dependency = all[id];
                    if (dependency.Definition.Role == ModuleRole.Editor)
                    {
                        throw new InvalidOperationException($"Runtime module {runtime.Id} cannot depend on Editor module {id} (transitively).");
                    }

                    foreach (var next in dependency.Dependencies)
                    {
                        CheckRole(next);
                    }
                }

                foreach (var id in runtime.Dependencies)
                {
                    CheckRole(id);
                }
            }

            var selected = new Dictionary<string, EvaluatedModule>(StringComparer.OrdinalIgnoreCase);

            void Select(string id)
            {
                if (!all.TryGetValue(id, out var module))
                {
                    throw new InvalidOperationException($"Unknown target entry: {id}");
                }

                if (!selected.TryAdd(module.Id, module))
                {
                    return;
                }

                foreach (var dependency in module.Dependencies)
                {
                    Select(dependency);
                }
            }

            foreach (var id in target.Modules)
            {
                Select(id);
            }

            configurations.Add(new(configuration, selected.ToImmutableDictionary(StringComparer.OrdinalIgnoreCase)));
        }

        var first = configurations[0].Modules;
        foreach (var configuration in configurations.Skip(1))
        {
            if (!first.Keys.ToHashSet(StringComparer.Ordinal).SetEquals(configuration.Modules.Keys) ||
                first.Any(pair => configuration.Modules[pair.Key].Definition.Role != pair.Value.Definition.Role))
            {
                throw new InvalidOperationException("Selected module IDs and roles must remain stable across Debug and Release.");
            }
        }

        return new(root, manifest, target, platform, architecture, configurations.ToImmutable(), tools);
    }

    private static ImmutableArray<string> ResolveDirectories(string root, string moduleDirectory, ImmutableArray<string> paths)
    {
        if (paths.IsDefault)
        {
            throw new InvalidOperationException("Rule collections must not be default ImmutableArrays.");
        }

        // Module-relative paths may reach sibling modules/shared headers, but stay within the owning project.
        return paths.Select(p =>
        {
            if (string.IsNullOrWhiteSpace(p) || Path.IsPathRooted(p))
            {
                throw new InvalidOperationException($"Expected a module-relative directory: {p}");
            }

            return Manifest.InputPath(root, Path.GetRelativePath(root, Path.GetFullPath(p, moduleDirectory)));
        }).Distinct(StringComparer.OrdinalIgnoreCase).ToImmutableArray();
    }

    private static ImmutableArray<string> Files(IEnumerable<string> directories, string[] extensions) => directories
        .Where(System.IO.Directory.Exists)
        .SelectMany(d => System.IO.Directory.EnumerateFiles(d, "*", SearchOption.AllDirectories))
        .Where(p => extensions.Contains(Path.GetExtension(p), StringComparer.OrdinalIgnoreCase))
        .Distinct(StringComparer.OrdinalIgnoreCase)
        .Order(StringComparer.Ordinal)
        .ToImmutableArray();
}
