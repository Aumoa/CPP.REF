using System.Collections.Immutable;
using System.Text.RegularExpressions;
using BuildTool.Rules;

namespace BuildTool.ProjectModel;

internal sealed record ManagedProjectModel(
    EvaluatedModule Module, string AssemblyName, ImmutableArray<string> Sources,
    ImmutableArray<string> References, ImmutableArray<string> MappingInputs)
{
    public ImmutableArray<HeaderTool.ManagedStructDefinition> Structs
    {
        get;
        init;
    } = [];

    public ImmutableArray<HeaderTool.ManagedEnumDefinition> Enums
    {
        get;
        init;
    } = [];

    public ImmutableArray<HeaderTool.ManagedClassDefinition> Classes
    {
        get;
        init;
    } = [];

    public static ImmutableArray<ManagedProjectModel> Create(EvaluatedProject project, EvaluatedConfiguration configuration)
    {
        // Native reflection and CoreObject lifetime do not require a CLR host.
        if (project.IsMobile)
        {
            return [];
        }

        var modules = configuration.Modules;
        var eligibility = new Dictionary<string, bool>(StringComparer.OrdinalIgnoreCase);
        bool IsEligible(string id)
        {
            if (!eligibility.TryGetValue(id, out var result))
            {
                var module = modules[id];
                result = !module.IsThirdParty && (id.Equals("libe.CoreObject", StringComparison.OrdinalIgnoreCase) ||
                    module.Dependencies.Any(IsEligible));
                eligibility.Add(id, result);
            }
            return result;
        }

        var pairs = ImmutableArray.CreateBuilder<ManagedProjectModel>();
        var mapped = new HashSet<string>(StringComparer.Ordinal);
        foreach (var module in modules.Values.OrderBy(module => module.Id, StringComparer.Ordinal))
        {
            var definition = module.Definition;
            void Error(string message) => throw new InvalidOperationException($"{module.RulesPath} ({module.Id}): {message}");
            if (definition.ScriptsPath.IsDefault || definition.ManagedReferences.IsDefault || definition.BindingMappings.IsDefault)
            {
                Error("Managed collections must not be default ImmutableArrays.");
            }
            if (!IsEligible(module.Id))
            {
                if ((!definition.ScriptsPath.IsEmpty && !definition.ScriptsPath.SequenceEqual(["Scripts"])) ||
                    !definition.ManagedReferences.IsEmpty || !definition.BindingMappings.IsEmpty)
                {
                    Error("Managed declarations require a CoreObject managed pair.");
                }
                continue;
            }

            var sources = definition.ScriptsPath.SelectMany(path => AuthoredFiles(module.ProjectRoot, module.Directory, path, true))
                .Distinct(StringComparer.OrdinalIgnoreCase).Order(StringComparer.Ordinal).ToImmutableArray();
            if (configuration.IsNativeGameModule(module.Id))
            {
                if (!sources.IsEmpty || !definition.ManagedReferences.IsEmpty)
                {
                    Error("The reloadable native game module cannot supply managed scripts or references in the editor target.");
                }
                continue;
            }

            var references = definition.ManagedReferences.AsEnumerable();
            if (!module.Id.Equals("libe.CoreObject", StringComparison.OrdinalIgnoreCase))
            {
                references = references.Append("libe.CoreObject");
            }
            var inputs = new SortedSet<string>(StringComparer.Ordinal);
            foreach (var mapping in definition.BindingMappings)
            {
                if (mapping is null)
                {
                    Error("Null binding mapping.");
                }
                var values = new[]
                {
                    mapping!.NativeType, mapping.ManagedType, mapping.ProviderModule, mapping.NativeHeader,
                };
                var converters = new[]
                {
                    mapping.NativeBoundaryType, mapping.ManagedBoundaryType, mapping.NativeToBoundary,
                    mapping.NativeFromBoundary, mapping.ManagedToBoundary, mapping.ManagedFromBoundary,
                };
                var hasConverters = mapping.ManagedScopedArgument || converters.Any(value => value is not null) || mapping.Forms != 0 ||
                    mapping.NativeCleanup is not null || mapping.ManagedCleanup is not null || mapping.BoundarySize != 0;
                if (hasConverters && (converters.Any(string.IsNullOrWhiteSpace) ||
                    converters.Any(value => value!.Contains('\n') || value.Contains('\r')) || mapping.Forms == 0))
                {
                    Error("Invalid manual binding conversion declaration; specify all boundary types, converters and forms.");
                }
                if (mapping.ManagedScopedArgument && (mapping.Forms & BindingValueForms.ReturnValue) != 0)
                {
                    Error("Scoped managed argument mappings cannot be returned.");
                }
                if (values.Any(string.IsNullOrWhiteSpace) || values.Any(value => value.Contains('\n') || value.Contains('\r')) ||
                    !Enum.IsDefined(mapping.Ownership) || mapping.BoundarySize < 0 ||
                    (mapping.Forms & ~(BindingValueForms.Value | BindingValueForms.ReadOnlyReference |
                        BindingValueForms.MutableReference | BindingValueForms.ReturnValue)) != 0 || mapping.InputFiles.IsDefault ||
                    mapping.NativeCleanup is not null && string.IsNullOrWhiteSpace(mapping.NativeCleanup) ||
                    mapping.ManagedCleanup is not null && string.IsNullOrWhiteSpace(mapping.ManagedCleanup))
                {
                    Error("Invalid manual binding mapping declaration.");
                }
                if (!Regex.IsMatch(mapping.ManagedType, @"^(global::)?[A-Za-z_][A-Za-z0-9_]*(\.[A-Za-z_][A-Za-z0-9_]*)*$"))
                {
                    Error($"Expected a qualified managed type name: {mapping.ManagedType}");
                }
                var nativeKey = Regex.Replace(mapping.NativeType, @"\s+", "").TrimStart(':');
                if (!mapped.Add(nativeKey))
                {
                    Error($"Duplicate native type mapping: {mapping.NativeType}");
                }
                references = references.Append(mapping.ProviderModule);
                foreach (var path in mapping.InputFiles)
                {
                    inputs.UnionWith(AuthoredFiles(module.ProjectRoot, module.Directory, path, false));
                }
            }

            var ids = references.Distinct(StringComparer.OrdinalIgnoreCase).Order(StringComparer.Ordinal).ToImmutableArray();
            foreach (var id in ids)
            {
                if (string.IsNullOrWhiteSpace(id) || !modules.TryGetValue(id, out var provider) || !IsEligible(id))
                {
                    Error($"Unknown managed provider in target graph: '{id}'. Add its native owner to the target dependencies.");
                }
                if (definition.Role == ModuleRole.Runtime && modules[id].Definition.Role == ModuleRole.Editor)
                {
                    Error($"Runtime managed project cannot reference Editor provider {id}.");
                }
                if (module.Owner == ProjectOwner.Engine && modules[id].Owner == ProjectOwner.Game)
                {
                    Error($"Engine managed project cannot reference Game provider {id}.");
                }
            }
            // A mapping may be implemented by its own assembly, but an explicit self-reference is an error.
            if (definition.ManagedReferences.Contains(module.Id, StringComparer.OrdinalIgnoreCase))
            {
                Error("Managed project cannot reference itself.");
            }
            pairs.Add(new(module, module.Id.Equals("libe.CoreObject", StringComparison.OrdinalIgnoreCase)
                ? "libe.Core" : module.Id, sources,
                ids.Where(id => !id.Equals(module.Id, StringComparison.OrdinalIgnoreCase)).ToImmutableArray(), inputs.ToImmutableArray()));
        }

        var result = ManagedClassModel.Apply(project, configuration, pairs.ToImmutable());
        var byId = result.ToDictionary(pair => pair.Module.Id, StringComparer.OrdinalIgnoreCase);
        var active = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var visited = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        void Visit(string id, bool runtime)
        {
            if (runtime && byId[id].Module.Definition.Role == ModuleRole.Editor)
            {
                throw new InvalidOperationException($"Runtime managed project cannot transitively reference Editor provider {id}.");
            }
            if (active.Contains(id))
            {
                throw new InvalidOperationException($"Managed reference cycle at {id}.");
            }
            if (!visited.Add(id))
            {
                return;
            }
            active.Add(id);
            foreach (var dependency in byId[id].References)
            {
                Visit(dependency, runtime);
            }
            active.Remove(id);
        }
        foreach (var pair in result)
        {
            visited.Clear();
            Visit(pair.Module.Id, pair.Module.Definition.Role == ModuleRole.Runtime);
        }
        if (result.Select(pair => pair.AssemblyName).Distinct(StringComparer.OrdinalIgnoreCase).Count() != result.Length)
        {
            throw new InvalidOperationException("Managed assembly names must be unique.");
        }
        return result;
    }

    internal static IEnumerable<string> AuthoredFiles(string root, string directory, string relative, bool source)
    {
        if (string.IsNullOrWhiteSpace(relative) || Path.IsPathRooted(relative))
        {
            throw new InvalidOperationException($"Expected a module-relative managed input path: '{relative}'.");
        }
        var path = Manifest.InputPath(root, Path.GetRelativePath(root, Path.GetFullPath(relative, directory)));
        // Check every ancestor as well as recursively visited entries; a symlink root must not bypass isolation.
        for (var current = path; !current.Equals(root, StringComparison.OrdinalIgnoreCase); current = Path.GetDirectoryName(current)!)
        {
            if ((File.Exists(current) || Directory.Exists(current)) && (File.GetAttributes(current) & FileAttributes.ReparsePoint) != 0 ||
                new[]
                {
                    "Artifacts", "bin", "obj", ".git", ".vs",
                }.Contains(Path.GetFileName(current), StringComparer.OrdinalIgnoreCase) ||
                Directory.Exists(current) && Manifest.IsProjectRoot(current))
            {
                throw new InvalidOperationException($"Managed input crosses generated, nested-project or reparse directory: {relative}");
            }
        }
        if (File.Exists(path))
        {
            if (source && !path.EndsWith(".cs", StringComparison.OrdinalIgnoreCase))
            {
                throw new InvalidOperationException($"Managed source must be a C# file: {path}");
            }
            return [path];
        }
        // Every Rules instance has Scripts by default; absence means this pair has no authored scripts yet.
        if (source && relative == "Scripts" && !Directory.Exists(path))
        {
            return [];
        }
        if (!source || !Directory.Exists(path))
        {
            throw new InvalidOperationException($"Missing managed input: {path}");
        }
        var files = new List<string>();
        void Walk(string current)
        {
            foreach (var child in Directory.EnumerateFileSystemEntries(current).Order(StringComparer.Ordinal))
            {
                if ((File.GetAttributes(child) & FileAttributes.ReparsePoint) != 0)
                {
                    continue;
                }
                if (Directory.Exists(child))
                {
                    if (!new[]
                    {
                        "Artifacts", "bin", "obj", ".git", ".vs",
                    }.Contains(Path.GetFileName(child), StringComparer.OrdinalIgnoreCase) &&
                        !Manifest.IsProjectRoot(child))
                    {
                        Walk(child);
                    }
                }
                else if (child.EndsWith(".cs", StringComparison.OrdinalIgnoreCase))
                {
                    files.Add(child);
                }
            }
        }
        Walk(path);
        return files;
    }
}
