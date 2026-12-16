using System.Collections.Immutable;
using System.Text.RegularExpressions;
using BuildTool.Rules;

namespace BuildTool.ProjectModel;

internal sealed record EvaluatedModule(
    ModuleDefinition Definition, string Directory, string RulesPath, string ProjectRoot, ProjectOwner Owner,
    BuildConfiguration Configuration,
    ImmutableArray<string> Sources, ImmutableArray<string> Headers,
    ImmutableArray<string> PublicIncludes, ImmutableArray<string> PrivateIncludes, ImmutableArray<string> TestDirectories, ImmutableArray<string> SolutionFiles)
{
    public ImmutableArray<HeaderTool.ReflectedType> ReflectedTypes
    {
        get;
        init;
    } = [];

    public SceneEventContract[] SceneEvents { get; init; } = [];

    public string Id => Definition.Id;
    public bool IsThirdParty => RulesPath.EndsWith(".ThirdParty.cs", StringComparison.Ordinal);
    public IEnumerable<string> Dependencies => Definition.PublicDependencies.Concat(Definition.PrivateDependencies);
    public IEnumerable<string> DeclaredDependencies => Dependencies.Concat(Definition.OptionalPrivateDependencies);
}

internal sealed record EvaluatedConfiguration(BuildConfiguration Name, ImmutableDictionary<string, EvaluatedModule> Modules)
{
    public TargetType TargetType
    {
        get;
        init;
    }

    public string? NativeGameModule { get; init; }

    public bool IsNativeGameModule(string id) => id.Equals(NativeGameModule, StringComparison.OrdinalIgnoreCase);

    public const string ToonRenderingModule = "libe.ToonRendering";

    public bool UsesToonRendering => Modules.ContainsKey(ToonRenderingModule);

    public string ToonRenderingDefinition => "LIBE_WITH_TOON_RENDERING=" + (UsesToonRendering ? "1" : "0");
}

internal sealed record EvaluatedProject(
    string Root, string ManifestPath, Manifest Manifest, TargetDefinition Target, string Platform, string Architecture,
    ImmutableArray<EvaluatedConfiguration> Configurations, ImmutableArray<string> Tools,
    ImmutableArray<TargetDefinition> Targets, string? EngineManifestPath)
{
    public string? EngineRoot => Path.GetDirectoryName(EngineManifestPath);
    public bool IsMobile => Platform is "Android" or "iOS" or "iOSSimulator";
    public bool UsesMetal => Platform is "MacOS" or "iOS" or "iOSSimulator";
    public bool OpensGameProject => Manifest.Owner == ProjectOwner.Game &&
        Target.OutputKind != TargetOutputKind.StaticLibrary &&
        Configurations[0].Modules[Target.EntryModule].Definition.Role == ModuleRole.Editor;

    public static async Task<EvaluatedProject> LoadAsync(
        string path, string targetName, string platform, string architecture,
        CancellationToken cancellationToken = default, string? enginePath = null)
    {
        if (!((platform is "Windows" or "Linux" && architecture == "x64") ||
            (platform is "MacOS" or "Android" or "iOS" or "iOSSimulator" && architecture == "arm64")))
        {
            throw new InvalidOperationException("BuildTool supports only Windows/Linux x64 and MacOS/Android/iOS/iOSSimulator arm64.");
        }

        var root = Path.GetDirectoryName(path)!;
        var manifest = Manifest.Load(path);
        var discovery = ProjectDiscovery.Scan(root);
        var engineRoot = Path.GetDirectoryName(enginePath);
        if (enginePath is not null && (manifest.Owner != ProjectOwner.Game || Manifest.Load(enginePath).Owner != ProjectOwner.Engine))
        {
            throw new InvalidOperationException("--engine requires a Game project and an Engine manifest.");
        }

        var engine = engineRoot is null ? null : ProjectDiscovery.Scan(engineRoot);
        var target = discovery.Targets.SingleOrDefault(t => t.Name == targetName)
            ?? throw new InvalidOperationException($"Unknown target '{targetName}'. Available: {string.Join(", ", discovery.Targets.Select(t => t.Name))}");
        var targets = discovery.Targets.AddRange(engine?.Targets ?? []);
        var tools = discovery.Tools.AddRange(engine?.Tools ?? []);
        using var rules = await RuleCompiler.LoadAsync(discovery.ModuleFiles, cancellationToken);
        using var engineRules = engine is null ? null : await RuleCompiler.LoadAsync(engine.ModuleFiles, cancellationToken);
        var configurations = ImmutableArray.CreateBuilder<EvaluatedConfiguration>();
        foreach (var configuration in Enum.GetValues<BuildConfiguration>())
        {
            var all = new Dictionary<string, EvaluatedModule>(StringComparer.OrdinalIgnoreCase);
            var unsupported = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            var compiledRules = rules.Rules.Select(rule => (Rule: rule, Root: root, Owner: manifest.Owner))
                .Concat(engineRules?.Rules.Select(rule => (Rule: rule, Root: engineRoot!, Owner: ProjectOwner.Engine)) ?? []);
            foreach (var (compiled, ownerRoot, owner) in compiledRules)
            {
                cancellationToken.ThrowIfCancellationRequested();
                var directory = Path.GetDirectoryName(compiled.FilePath)!;
                var type = compiled.Type;
                var rule = (ModuleRules)Activator.CreateInstance(type)!;
                if (rule.UnsupportedPlatforms.TryGetValue(platform, out var unsupportedId))
                {
                    Manifest.ValidateName(unsupportedId);
                    if (!unsupported.Add(unsupportedId))
                    {
                        throw new InvalidOperationException($"Duplicate unsupported module ID: {unsupportedId}");
                    }
                    continue;
                }
                var moduleConfiguration = configuration == BuildConfiguration.DebugGame
                    ? owner == ProjectOwner.Game && rule is not ThirdPartyRules ? BuildConfiguration.Debug : BuildConfiguration.Development
                    : configuration;
                var definition = rule.Evaluate(new(ownerRoot, directory, target.Name, platform, architecture, moduleConfiguration, target.OutputKind)
                    {
                        TargetType = target.Type,
                        TargetConfiguration = configuration,
                        NativeGameModule = target.NativeGameModule,
                    })
                    ?? throw new InvalidOperationException($"Rule '{type.FullName}' returned null.");
                definition = definition with
                {
                    ScriptsPath = rule.ScriptsPath.ToImmutableArray(),
                };
                Manifest.ValidateName(definition.Id);
                if (rule is ThirdPartyRules && !definition.Id.StartsWith("ThirdParty.", StringComparison.Ordinal))
                {
                    throw new InvalidOperationException($"Third-party rule {type.FullName} must use a ThirdParty-prefixed ID.");
                }
                if (!Enum.IsDefined(definition.Role))
                {
                    throw new InvalidOperationException($"Invalid role in {definition.Id}.");
                }

                foreach (var values in new[]
                {
                    definition.PublicDependencies,
                    definition.PrivateDependencies,
                    definition.OptionalPrivateDependencies,
                    definition.PublicDefinitions,
                    definition.PrivateDefinitions,
                    definition.SystemLibraries,
                    definition.Frameworks,
                    definition.RuntimeAssets,
                })
                {
                    if (values.IsDefault || values.Any(string.IsNullOrWhiteSpace))
                    {
                        throw new InvalidOperationException($"{definition.Id} contains an invalid rule collection.");
                    }
                }

                if (definition.DisabledWarnings.IsDefault || definition.DisabledWarnings.Any(value =>
                    !Regex.IsMatch(value, platform == "Windows" ? @"^[0-9]{4,5}$" : @"^[a-z][a-z0-9-]*$")))
                {
                    throw new InvalidOperationException($"{definition.Id}: invalid disabled warning identifier.");
                }

                foreach (var library in definition.SystemLibraries)
                {
                    if (!Regex.IsMatch(library, @"^[A-Za-z][A-Za-z0-9_.+\-]*$"))
                    {
                        throw new InvalidOperationException($"{definition.Id}: invalid system library name '{library}'.");
                    }
                }

                foreach (var framework in definition.Frameworks)
                {
                    if (!Regex.IsMatch(framework, @"^[A-Za-z][A-Za-z0-9_]*$"))
                    {
                        throw new InvalidOperationException($"{definition.Id}: invalid framework name '{framework}'.");
                    }
                }

                foreach (var dependency in definition.PublicDependencies.Concat(definition.PrivateDependencies)
                    .Concat(definition.OptionalPrivateDependencies))
                {
                    Manifest.ValidateName(dependency);
                }

                var solutionFiles = rule is ThirdPartyRules
                    ? ResolveSolutionFiles(ownerRoot, directory, compiled.FilePath, definition.SolutionDirectories, definition.SolutionFiles)
                    : ImmutableArray<string>.Empty;
                var publicIncludes = ResolveDirectories(ownerRoot, directory, definition.PublicIncludePaths);
                var privateIncludes = ResolveDirectories(ownerRoot, directory, definition.PrivateIncludePaths);
                if (definition.Shaders.IsDefault || definition.Shaders.Any(shader =>
                    shader is null || !Regex.IsMatch(shader.Name, @"^[A-Za-z][A-Za-z0-9]*$") ||
                    (shader.Profile switch
                    {
                        "metal-library" => platform is not ("MacOS" or "iOS" or "iOSSimulator") || shader.EntryPoint != "",
                        "lib_6_3" => platform is not ("Windows" or "Linux" or "Android") || shader.EntryPoint != "",
                        "cs_6_5" => platform is not ("MacOS" or "iOS" or "iOSSimulator") ||
                            !Regex.IsMatch(shader.EntryPoint, @"^[A-Za-z][A-Za-z0-9_]*$") ||
                            !string.Equals(Path.GetExtension(shader.Source), ".hlsl", StringComparison.OrdinalIgnoreCase),
                        "vs_6_0" or "ps_6_0" or "ps_6_5" or "cs_6_0" =>
                            !Regex.IsMatch(shader.EntryPoint, @"^[A-Za-z][A-Za-z0-9_]*$") ||
                            (platform is "MacOS" or "iOS" or "iOSSimulator" &&
                                !string.Equals(Path.GetExtension(shader.Source), ".hlsl", StringComparison.OrdinalIgnoreCase)),
                        _ => true,
                    })) ||
                    definition.Shaders.Select(shader => shader.Name).Distinct(StringComparer.OrdinalIgnoreCase).Count() != definition.Shaders.Length)
                {
                    throw new InvalidOperationException($"{definition.Id}: invalid shader definitions.");
                }

                foreach (var shader in definition.Shaders)
                {
                    Manifest.ValidateName(shader.Name);
                    if (string.IsNullOrWhiteSpace(shader.Source) || Path.IsPathRooted(shader.Source))
                    {
                        throw new InvalidOperationException($"{definition.Id}: expected a module-relative shader source.");
                    }

                    var shaderPath = Manifest.InputPath(ownerRoot, Path.GetRelativePath(ownerRoot, Path.GetFullPath(shader.Source, directory)));
                    if (!File.Exists(shaderPath))
                    {
                        throw new InvalidOperationException($"Shader source does not exist: {shaderPath}");
                    }
                }

                if (!definition.Shaders.IsEmpty)
                {
                    privateIncludes = privateIncludes.Add(Path.Combine(root, "Artifacts", "Obj", target.Name,
                        platform, architecture, configuration.ToString(), definition.Id, "Shaders"));
                }

                var testDirectories = ResolveDirectories(ownerRoot, directory, definition.TestPaths);
                var sourceDirs = ResolveDirectories(ownerRoot, directory, definition.SourceDirectories);
                var explicitSources = ResolveDirectories(ownerRoot, directory, definition.SourceFiles);
                foreach (var source in explicitSources)
                {
                    if (!File.Exists(source) || !new[]
                    {
                        ".c", ".cpp", ".cc", ".cxx", ".mm",
                    }.Contains(Path.GetExtension(source), StringComparer.OrdinalIgnoreCase))
                    {
                        throw new InvalidOperationException($"{definition.Id}: invalid explicit native source '{source}'.");
                    }
                }

                var sources = Files(sourceDirs, [".c", ".cpp", ".cc", ".cxx", ".mm"])
                    .Concat(explicitSources).Distinct(StringComparer.OrdinalIgnoreCase).Order(StringComparer.Ordinal).ToImmutableArray();
                var headers = Files(publicIncludes.Concat(privateIncludes).Concat(sourceDirs), [".h", ".hpp", ".inl", ".inc"]);
                if (definition.GenerateReflection)
                {
                    publicIncludes = publicIncludes.Add(Path.Combine(root, "Artifacts", "Generated", "Reflection",
                        target.Name, platform, architecture, configuration.ToString(), definition.Id));
                }

                var events = Array.Empty<SceneEventContract>();
                if (definition.SceneEventContract is { } contract)
                {
                    var contractPath = ManagedProjectModel.AuthoredFiles(ownerRoot, directory, contract, false).Single();
                    events = SceneEventContract.Read(contractPath);
                    if (!sources.IsEmpty)
                    {
                        privateIncludes = privateIncludes.Add(Path.Combine(root, "Artifacts", "Generated", "Bindings",
                            target.Name, platform, architecture, configuration.ToString(), "Native", definition.Id));
                    }
                }

                if (sources.IsEmpty && headers.IsEmpty && (rule is ThirdPartyRules || definition.GenerateReflection ||
                    definition.ManagedReferences.IsEmpty || !definition.ScriptsPath.Any(path =>
                        ManagedProjectModel.AuthoredFiles(ownerRoot, directory, path, true).Any())))
                {
                    throw new InvalidOperationException($"{definition.Id} has no C++ sources or headers.");
                }

                if (sources.IsEmpty && (!definition.PrivateDependencies.IsEmpty || !definition.OptionalPrivateDependencies.IsEmpty ||
                    !definition.PrivateDefinitions.IsEmpty ||
                    !definition.SystemLibraries.IsEmpty || !definition.Frameworks.IsEmpty || !definition.Shaders.IsEmpty || definition.LinkWholeArchive))
                {
                    throw new InvalidOperationException($"Header-only module {definition.Id} cannot declare private dependencies, private definitions, system libraries, or whole-archive linking.");
                }

                if (!all.TryAdd(
                    definition.Id,
                    new(definition, directory, compiled.FilePath, ownerRoot, owner, moduleConfiguration,
                        sources, headers, publicIncludes, privateIncludes, testDirectories, solutionFiles)
                    {
                        SceneEvents = events,
                    }))
                {
                    throw new InvalidOperationException($"Duplicate module ID: {definition.Id}");
                }
            }

            foreach (var id in unsupported)
            {
                if (all.ContainsKey(id))
                {
                    throw new InvalidOperationException($"Duplicate module ID: {id}");
                }
            }

            // Validate available modules, including those outside the selected graph.
            var visited = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            var active = new HashSet<string>(StringComparer.OrdinalIgnoreCase);

            void Visit(string id)
            {
                if (unsupported.Contains(id))
                {
                    return;
                }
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
                foreach (var dependency in module.DeclaredDependencies)
                {
                    if (unsupported.Contains(dependency))
                    {
                        continue;
                    }
                    if (!all.TryGetValue(dependency, out var other))
                    {
                        throw new InvalidOperationException($"{id}: unknown dependency {dependency}.");
                    }

                    if (module.Definition.Role == ModuleRole.Runtime && other.Definition.Role == ModuleRole.Editor)
                    {
                        throw new InvalidOperationException($"Runtime module {id} cannot depend on Editor module {dependency}.");
                    }

                    if (module.Owner == ProjectOwner.Engine && other.Owner == ProjectOwner.Game)
                    {
                        throw new InvalidOperationException($"Engine module {id} cannot depend on Game module {dependency}.");
                    }

                    Visit(dependency);
                }

                active.Remove(id);
            }

            foreach (var id in all.Keys)
            {
                Visit(id);
            }

            foreach (var module in all.Values.Where(m => m.Definition.GenerateReflection))
            {
                var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                bool DependsOnCoreObject(string id)
                {
                    if (!seen.Add(id))
                    {
                        return false;
                    }
                    return id.Equals("libe.CoreObject", StringComparison.OrdinalIgnoreCase) ||
                        (all.TryGetValue(id, out var dependency) && dependency.Dependencies.Any(DependsOnCoreObject));
                }

                if (!DependsOnCoreObject(module.Id))
                {
                    throw new InvalidOperationException($"{module.Id} enables reflection but does not depend on libe.CoreObject.");
                }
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

                    if (unsupported.Contains(id))
                    {
                        return;
                    }
                    var dependency = all[id];
                    if (dependency.Definition.Role == ModuleRole.Editor)
                    {
                        throw new InvalidOperationException($"Runtime module {runtime.Id} cannot depend on Editor module {id} (transitively).");
                    }

                    foreach (var next in dependency.DeclaredDependencies)
                    {
                        CheckRole(next);
                    }
                }

                foreach (var id in runtime.DeclaredDependencies)
                {
                    CheckRole(id);
                }
            }

            var selected = new Dictionary<string, EvaluatedModule>(StringComparer.OrdinalIgnoreCase);

            void Select(string id)
            {
                if (unsupported.Contains(id))
                {
                    throw new InvalidOperationException($"Module '{id}' does not support platform '{platform}'.");
                }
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

            foreach (var registered in targets)
            {
                if (!all.ContainsKey(registered.EntryModule) && !unsupported.Contains(registered.EntryModule))
                {
                    throw new InvalidOperationException($"Unknown target entry: {registered.EntryModule} in {registered.FilePath}");
                }
                if (!registered.AdditionalModules.IsDefaultOrEmpty && registered.AdditionalModules.Any(id => !all.ContainsKey(id) && !unsupported.Contains(id)))
                {
                    throw new InvalidOperationException($"Unknown additional module in {registered.FilePath}. Check additionalModules and --engine.");
                }
            }

            if (unsupported.Contains(target.EntryModule))
            {
                throw new InvalidOperationException($"Module '{target.EntryModule}' does not support platform '{platform}'.");
            }
            if (all[target.EntryModule].IsThirdParty)
            {
                throw new InvalidOperationException("A third-party dependency cannot be a target entry module.");
            }
            Select(target.EntryModule);
            foreach (var id in target.AdditionalModules)
            {
                Select(id);
            }

            // Resolve after all roots have been visited so selection order cannot affect compilation.
            foreach (var module in selected.Values.Where(m => !m.Definition.OptionalPrivateDependencies.IsEmpty).ToArray())
            {
                var definition = module.Definition;
                var enabled = definition.OptionalPrivateDependencies.Where(selected.ContainsKey);
                selected[module.Id] = module with
                {
                    Definition = definition with
                    {
                        PrivateDependencies = definition.PrivateDependencies.Union(enabled, StringComparer.OrdinalIgnoreCase).ToImmutableArray(),
                        OptionalPrivateDependencies = [],
                    },
                };
            }

            if (target.OutputKind != TargetOutputKind.StaticLibrary && all[target.EntryModule].Sources.IsEmpty)
            {
                throw new InvalidOperationException("An executable entry module must contain C++ sources.");
            }

            if (target.OutputKind != TargetOutputKind.StaticLibrary && all[target.EntryModule].Definition.LinkWholeArchive)
            {
                throw new InvalidOperationException("An executable entry module cannot request whole-archive linking for itself.");
            }

            if (target.Type == TargetType.Server && selected.Values.Any(module => module.Definition.Role == ModuleRole.Editor))
            {
                throw new InvalidOperationException($"Server target '{target.Name}' cannot include Editor modules.");
            }

            if (target.Type == TargetType.Server && selected.Values.Any(module => !module.Definition.Shaders.IsEmpty))
            {
                throw new InvalidOperationException($"Server target '{target.Name}' cannot include modules that compile shaders.");
            }

            var refreshed = await ReadReflectionAsync(root, selected.Values, cancellationToken);
            foreach (var module in refreshed)
            {
                selected[module.Id] = module;
            }
            configurations.Add(new(configuration, selected.ToImmutableDictionary(StringComparer.OrdinalIgnoreCase))
            {
                TargetType = target.Type,
                NativeGameModule = target.NativeGameModule,
            });
        }

        var first = configurations[0].Modules;
        foreach (var configuration in configurations.Skip(1))
        {
            if (!first.Keys.ToHashSet(StringComparer.Ordinal).SetEquals(configuration.Modules.Keys) ||
                first.Any(pair => configuration.Modules[pair.Key].Definition.Role != pair.Value.Definition.Role ||
                    configuration.Modules[pair.Key].Sources.IsEmpty != pair.Value.Sources.IsEmpty))
            {
                throw new InvalidOperationException("Selected module IDs, roles, and header-only status must remain stable across configurations.");
            }
        }

        var project = new EvaluatedProject(root, path, manifest, target, platform, architecture, configurations.ToImmutable(), tools, targets, enginePath);
        if (project.IsMobile && target.ScriptEntryPoint is not null)
        {
            throw new InvalidOperationException($"{platform} supports native targets without managed startup.");
        }

        if (project.IsMobile && first.ContainsKey("libe.ManagedHost"))
        {
            throw new InvalidOperationException($"{platform} does not support libe.ManagedHost.");
        }

        if (target.StartupModule is { } startupModule &&
            (!project.OpensGameProject || !first.TryGetValue(startupModule, out var startup) ||
                startup.IsThirdParty || startup.Owner != ProjectOwner.Game))
        {
            throw new InvalidOperationException($"startupModule must name a Game module in the selected editor target: {target.FilePath}");
        }

        foreach (var configuration in project.Configurations)
        {
            if (target.NativeGameModule is { } nativeGameModule)
            {
                var module = configuration.Modules[nativeGameModule];
                if (platform != "Windows" || !project.OpensGameProject ||
                    module.Owner != ProjectOwner.Game || module.IsThirdParty || module.Definition.Role != ModuleRole.Runtime ||
                    module.Sources.IsEmpty || module.Definition.LinkWholeArchive ||
                    !module.Definition.BindingMappings.IsEmpty ||
                    module.Dependencies.Any(id => configuration.Modules[id].Owner == ProjectOwner.Game) ||
                    configuration.Modules.Values.Any(value => value.Dependencies.Contains(nativeGameModule, StringComparer.OrdinalIgnoreCase)))
                {
                    throw new InvalidOperationException(
                        $"nativeGameModule requires a Windows Game editor target and a leaf Game runtime module with native sources, engine dependencies, and no manual native binding mappings: {target.FilePath}");
                }
            }
            var pairs = ManagedProjectModel.Create(project, configuration);
            if (target.ManagedGameModule is { } managedGameModule)
            {
                var module = configuration.Modules[managedGameModule];
                var pair = pairs.FirstOrDefault(value => value.Module.Id.Equals(managedGameModule, StringComparison.OrdinalIgnoreCase));
                if (project.IsMobile || !project.OpensGameProject || target.ScriptEntryPoint is null ||
                    module.Owner != ProjectOwner.Game || module.Definition.Role != ModuleRole.Runtime ||
                    !module.Sources.IsEmpty || module.Definition.GenerateReflection || !module.Definition.BindingMappings.IsEmpty ||
                    pair is null || pair.References.Any(id => configuration.Modules[id].Owner == ProjectOwner.Game) ||
                    pairs.Any(value => value.References.Contains(managedGameModule, StringComparer.OrdinalIgnoreCase)))
                {
                    throw new InvalidOperationException(
                        $"managedGameModule requires a desktop Game editor with managed startup and a C# runtime module with only engine references and no native sources or bindings: {target.FilePath}");
                }
            }
        }

        var managedIds = ManagedProjectModel.Create(project, project.Configurations[0]).Select(pair => pair.Module.Id).ToArray();
        if (project.Configurations.Skip(1).Any(configuration =>
            !managedIds.SequenceEqual(ManagedProjectModel.Create(project, configuration).Select(pair => pair.Module.Id))))
        {
            throw new InvalidOperationException("Managed pair eligibility must remain stable across configurations.");
        }

        return project;
    }

    public async Task<EvaluatedProject> RefreshReflectionAsync(BuildConfiguration name, CancellationToken cancellationToken)
    {
        var configuration = Configurations.Single(value => value.Name == name);
        var modules = configuration.Modules.ToBuilder();
        foreach (var module in await ReadReflectionAsync(Root, modules.Values, cancellationToken))
        {
            modules[module.Id] = module;
        }
        return this with
        {
            Configurations = Configurations.Select(value => value.Name == name
                ? value with
                {
                    Modules = modules.ToImmutable(),
                }
                : value).ToImmutableArray(),
        };
    }

    private static async Task<EvaluatedModule[]> ReadReflectionAsync(string root, IEnumerable<EvaluatedModule> modules,
        CancellationToken cancellationToken)
    {
        var reflected = modules.Where(module => module.Definition.GenerateReflection).ToArray();
        var parsed = new EvaluatedModule[reflected.Length];
        await Parallel.ForEachAsync(Enumerable.Range(0, reflected.Length), new ParallelOptions
        {
            MaxDegreeOfParallelism = Math.Max(1, Math.Min(Environment.ProcessorCount, 8)),
            CancellationToken = cancellationToken,
        }, async (index, token) =>
        {
            var module = reflected[index];
            var paths = module.PublicIncludes.Concat(module.PrivateIncludes)
                .Where(path => !Path.GetRelativePath(root, path).StartsWith(
                    "Artifacts" + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase)).ToArray();
            parsed[index] = module with
            {
                ReflectedTypes = await HeaderTool.MetadataGenerator.ReadTypesAsync(module.Directory, paths, token),
            };
        });
        return parsed;
    }

    private static ImmutableArray<string> ResolveSolutionFiles(string root, string directory, string rulesPath,
        ImmutableArray<string> directories, ImmutableArray<string> files)
    {
        if (directories.IsDefault || files.IsDefault)
        {
            throw new InvalidOperationException("Solution display collections must not be default.");
        }

        string Resolve(string path)
        {
            if (string.IsNullOrWhiteSpace(path) || Path.IsPathRooted(path))
            {
                throw new InvalidOperationException($"Expected a third-party-relative solution path: {path}");
            }
            var full = Manifest.InputPath(root, Path.GetRelativePath(root, Path.GetFullPath(path, directory)));
            var relative = Path.GetRelativePath(directory, full);
            if (relative == ".." || relative.StartsWith(".." + Path.DirectorySeparatorChar) || Path.IsPathRooted(relative))
            {
                throw new InvalidOperationException($"Solution path escapes its third-party directory: {path}");
            }
            return full;
        }

        var result = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
        {
            rulesPath,
        };
        foreach (var path in files.Select(Resolve))
        {
            if (!File.Exists(path) || (File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0)
            {
                throw new InvalidOperationException($"Solution file is missing or a reparse point: {path}");
            }
            result.Add(path);
        }
        foreach (var path in directories.Select(Resolve))
        {
            if (!System.IO.Directory.Exists(path) || (File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0)
            {
                throw new InvalidOperationException($"Solution directory is missing or a reparse point: {path}");
            }
            var options = new EnumerationOptions
            {
                RecurseSubdirectories = true,
                AttributesToSkip = FileAttributes.ReparsePoint,
            };
            foreach (var file in System.IO.Directory.EnumerateFiles(path, "*", options))
            {
                result.Add(file);
            }
        }
        return result.Order(StringComparer.Ordinal).ToImmutableArray();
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
