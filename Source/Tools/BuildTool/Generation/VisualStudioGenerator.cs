using System.Security.Cryptography;
using System.Text;
using System.Xml.Linq;
using BuildTool.ProjectModel;
using BuildTool.Rules;

namespace BuildTool.Generation;

internal static class VisualStudioGenerator
{
    private static readonly XNamespace Ns = "http://schemas.microsoft.com/developer/msbuild/2003";

    private static XElement E(string name, params object[] content) => new(Ns + name, content);

    private static XAttribute A(string name, string value) => new(name, value);

    private static string Condition(BuildConfiguration configuration) => $"'$(Configuration)|$(Platform)'=='{configuration}|x64'";

    private static string Id(string key) =>
        new Guid(SHA256.HashData(Encoding.UTF8.GetBytes(key)).AsSpan(0, 16))
            .ToString("B")
            .ToUpperInvariant();

    private static string Win(string path) => path.Replace('/', '\\');

    private static string Relative(string directory, string path) => Win(Path.GetRelativePath(directory, path));

    private static string ProjectPath(EvaluatedProject project, string module) =>
        Path.Combine(project.Root, "Artifacts", "Projects", project.Target.Name, module, module + ".vcxproj");

    private static string ModuleGuid(string id) => Id("module:" + id);

    private static bool IsExecutable(EvaluatedProject project, string id) =>
        project.Target.OutputKind != TargetOutputKind.StaticLibrary &&
        string.Equals(project.Target.EntryModule, id, StringComparison.OrdinalIgnoreCase);

    public static string Generate(EvaluatedProject project)
    {
        // Prepare everything before replacing IDE files. Invalid graphs leave the previous solution intact.
        var outputs = new SortedDictionary<string, string>(StringComparer.Ordinal);
        foreach (var module in project.Configurations[0].Modules.Values.OrderBy(m => m.Id, StringComparer.Ordinal))
        {
            var path = ProjectPath(project, module.Id);
            outputs.Add(path, NativeProject(project, module.Id));
            outputs.Add(path + ".filters", Filters(project, module.Id));
        }

        var solution = Path.Combine(project.Root, project.Manifest.Name + ".sln");
        outputs.Add(solution, Solution(project));
        foreach (var (path, content) in outputs)
        {
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            var normalized = content.Replace("\r\n", "\n").Replace("\n", "\r\n");
            if (!File.Exists(path) || File.ReadAllText(path) != normalized)
            {
                File.WriteAllText(path, normalized, new UTF8Encoding(false));
            }
        }

        return solution;
    }

    private static IEnumerable<EvaluatedModule> PublicClosure(EvaluatedConfiguration configuration, string id)
    {
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var result = new List<EvaluatedModule>();

        void Visit(string next)
        {
            if (!seen.Add(next))
            {
                return;
            }

            var module = configuration.Modules[next];
            result.Add(module);
            foreach (var dependency in module.Definition.PublicDependencies)
            {
                Visit(dependency);
            }
        }

        Visit(id);
        return result;
    }

    private sealed record NativeItem(string Kind, string Path, string Filter);

    private static NativeItem[] NativeItems(EvaluatedProject project, string id)
    {
        var items = project.Configurations.SelectMany(configuration =>
        {
            var module = configuration.Modules[id];

            string Filter(string path) =>
                Win(Path.GetDirectoryName(Path.GetRelativePath(module.Directory, path)) ?? "");

            return module.Sources.Select(path => new NativeItem("ClCompile", path, Filter(path)))
                .Concat(module.Headers.Select(path => new NativeItem("ClInclude", path, Filter(path))))
                .Append(new("None", module.RulesPath, ""));
        });

        return items
            .Concat(project.Targets
                .Where(target => string.Equals(target.EntryModule, id, StringComparison.OrdinalIgnoreCase))
                .Select(target => new NativeItem("None", target.FilePath, "")))
            .DistinctBy(item => (item.Kind, item.Path))
            .OrderBy(item => item.Kind, StringComparer.Ordinal)
            .ThenBy(item => item.Path, StringComparer.Ordinal)
            .ToArray();
    }

    private static string NativeProject(EvaluatedProject project, string id)
    {
        var directory = Path.GetDirectoryName(ProjectPath(project, id))!;
        var xml = E("Project", A("DefaultTargets", "Build"),
            E("ItemGroup", A("Label", "ProjectConfigurations"),
                project.Configurations.Select(configuration =>
                    E("ProjectConfiguration", A("Include", $"{configuration.Name}|x64"),
                        E("Configuration", configuration.Name),
                        E("Platform", "x64")))),
            E("PropertyGroup", A("Label", "Globals"),
                E("ProjectGuid", ModuleGuid(id)),
                E("ProjectName", id),
                E("RootNamespace", project.Manifest.Name),
                E("WindowsTargetPlatformVersion", "10.0")),
            E("Import", A("Project", @"$(VCTargetsPath)\Microsoft.Cpp.Default.props")));

        foreach (var configuration in project.Configurations)
        {
            xml.Add(E("PropertyGroup", A("Label", "Configuration"), A("Condition", Condition(configuration.Name)),
                E("ConfigurationType", IsExecutable(project, id) ? "Application"
                    : configuration.Modules[id].Sources.IsEmpty ? "Utility" : "StaticLibrary"),
                E("PlatformToolset", "v145"),
                E("UseDebugLibraries", configuration.Name == BuildConfiguration.Debug ? "true" : "false"),
                E("CharacterSet", "Unicode")));
        }

        xml.Add(E("Import", A("Project", @"$(VCTargetsPath)\Microsoft.Cpp.props")));

        foreach (var configuration in project.Configurations)
        {
            var module = configuration.Modules[id];
            var debug = configuration.Name == BuildConfiguration.Debug;
            var exports = module.Dependencies
                .SelectMany(dependency => PublicClosure(configuration, dependency))
                .DistinctBy(dependency => dependency.Id)
                .ToArray();
            var includes = module.PublicIncludes
                .Concat(module.PrivateIncludes)
                .Concat(exports.SelectMany(dependency => dependency.PublicIncludes))
                .Distinct(StringComparer.OrdinalIgnoreCase)
                .Select(path => "$(MSBuildThisFileDirectory)" + Relative(directory, path));
            var defines = module.Definition.PublicDefinitions
                .Concat(module.Definition.PrivateDefinitions)
                .Concat(exports.SelectMany(dependency => dependency.Definition.PublicDefinitions))
                .Distinct(StringComparer.Ordinal);

            string Output(string kind) => "$(MSBuildThisFileDirectory)" + Relative(directory,
                Path.Combine(project.Root, "Artifacts", kind, project.Target.Name, project.Platform, project.Architecture,
                    configuration.Name.ToString(), id)) + "\\";

            xml.Add(E("PropertyGroup", A("Condition", Condition(configuration.Name)),
                E("OutDir", Output("Bin")),
                E("IntDir", Output("Obj")),
                E("TargetName", id)));
            var settings = E("ItemDefinitionGroup", A("Condition", Condition(configuration.Name)),
                E("ClCompile",
                    E("AdditionalIncludeDirectories", string.Join(';', includes) + ";%(AdditionalIncludeDirectories)"),
                    E("PreprocessorDefinitions", string.Join(';', defines.Prepend(debug ? "_DEBUG" : "NDEBUG")) + ";%(PreprocessorDefinitions)"),
                    E("LanguageStandard", "stdcpp23"),
                    E("ConformanceMode", "true"),
                    E("WarningLevel", "Level4"),
                    E("ExceptionHandling", "Sync"),
                    E("PrecompiledHeader", "NotUsing"),
                    E("Optimization", debug ? "Disabled" : "MaxSpeed"),
                    E("RuntimeLibrary", debug ? "MultiThreadedDebugDLL" : "MultiThreadedDLL"),
                    E("DebugInformationFormat", debug ? "ProgramDatabase" : "None"),
                    E("AdditionalOptions", "/utf-8 /Zc:__cplusplus %(AdditionalOptions)")));
            if (IsExecutable(project, id))
            {
                // Explicitly link the selected closure once; ProjectReferences provide build ordering only.
                string LibraryPath(EvaluatedModule dependency) => "$(MSBuildThisFileDirectory)" + Relative(directory,
                    Path.Combine(project.Root, "Artifacts", "Bin", project.Target.Name,
                        project.Platform, project.Architecture, configuration.Name.ToString(),
                        dependency.Id, dependency.Id + ".lib"));

                var archives = configuration.Modules.Values
                    .Where(dependency => dependency.Id != id && !dependency.Sources.IsEmpty)
                    .OrderBy(dependency => dependency.Id, StringComparer.Ordinal)
                    .ToArray();
                var wholeArchives = archives.Where(dependency => dependency.Definition.LinkWholeArchive)
                    .Select(dependency => "/WHOLEARCHIVE:\"" + LibraryPath(dependency) + "\"");
                var libraries = archives.Select(LibraryPath)
                    .Concat(configuration.Modules.Values.SelectMany(dependency => dependency.Definition.SystemLibraries))
                    .Distinct(StringComparer.OrdinalIgnoreCase);
                settings.Add(E("Link",
                    E("SubSystem", project.Target.OutputKind == TargetOutputKind.WindowedExecutable ? "Windows" : "Console"),
                    E("GenerateDebugInformation", debug ? "true" : "false"),
                    E("AdditionalDependencies", string.Join(';', libraries) + ";%(AdditionalDependencies)"),
                    E("AdditionalOptions", string.Join(' ', wholeArchives) + " %(AdditionalOptions)")));
            }

            xml.Add(settings);
        }

        // VC++'s IDE requires unconditional, unique project items. Conditions belong on metadata.
        var files = E("ItemGroup");
        foreach (var item in NativeItems(project, id))
        {
            var element = E(item.Kind, A("Include", Relative(directory, item.Path)));
            if (item.Kind == "ClCompile")
            {
                foreach (var configuration in project.Configurations)
                {
                    if (!configuration.Modules[id].Sources.Contains(item.Path))
                    {
                        element.Add(E("ExcludedFromBuild", A("Condition", Condition(configuration.Name)), "true"));
                    }
                }
            }

            files.Add(element);
        }

        xml.Add(files);

        var dependencies = project.Configurations
            .SelectMany(configuration => configuration.Modules[id].Dependencies
                .Select(dependency => configuration.Modules[dependency].Id))
            .Distinct(StringComparer.OrdinalIgnoreCase)
            .Order(StringComparer.Ordinal);
        var references = E("ItemGroup");
        foreach (var dependency in dependencies)
        {
            var reference = E("ProjectReference", A("Include", Relative(directory, ProjectPath(project, dependency))),
                E("Project", ModuleGuid(dependency)),
                E("LinkLibraryDependencies", "false"));

            foreach (var configuration in project.Configurations)
            {
                if (!configuration.Modules[id].Dependencies.Contains(dependency, StringComparer.OrdinalIgnoreCase))
                {
                    reference.Add(E("BuildReference", A("Condition", Condition(configuration.Name)), "false"));
                }
            }

            references.Add(reference);
        }

        if (references.HasElements)
        {
            xml.Add(references);
        }

        xml.Add(E("Import", A("Project", @"$(VCTargetsPath)\Microsoft.Cpp.targets")));
        return xml.ToString() + "\n";
    }

    private static string Filters(EvaluatedProject project, string id)
    {
        var directory = Path.GetDirectoryName(ProjectPath(project, id))!;
        var items = NativeItems(project, id);
        var filters = new SortedSet<string>(StringComparer.Ordinal);
        foreach (var item in items)
        {
            var filter = item.Filter;
            while (filter.Length > 0)
            {
                filters.Add(filter);
                var separator = filter.LastIndexOf('\\');
                filter = separator < 0 ? "" : filter[..separator];
            }
        }

        return E("Project",
            E("ItemGroup", filters.Select(filter =>
                E("Filter", A("Include", filter),
                    E("UniqueIdentifier", Id("filter:" + id + ":" + filter))))),
            E("ItemGroup", items.Select(item =>
            {
                var element = E(item.Kind, A("Include", Relative(directory, item.Path)));
                if (item.Filter.Length > 0)
                {
                    element.Add(E("Filter", item.Filter));
                }

                return element;
            }))).ToString() + "\n";
    }

    private static string Solution(EvaluatedProject project)
    {
        const string folderType = "{2150E333-8FDC-42A3-9474-1A3956D46DE8}";
        const string cppType = "{8BC9CEB8-8B4A-11D0-8D11-00A0C91BC942}";
        const string csType = "{FAE04EC0-301F-11D3-BF4B-00C04F79EFBC}";
        var owner = project.Manifest.Owner.ToString();
        var folders = new SortedSet<string>(StringComparer.Ordinal)
        {
            owner,
        };
        var entries = new List<(string Name, string Path, string Guid, string Type, string Folder, bool Native)>();
        foreach (var module in project.Configurations[0].Modules.Values.OrderBy(m => m.Id, StringComparer.Ordinal))
        {
            var folder = module.Definition.Role == ModuleRole.Tool ? "Tools" : $"{project.Manifest.Owner}/{module.Definition.Role}";
            var shortName = module.Id.Split('.')[^1];
            var name = project.Configurations[0].Modules.Keys.Count(k => k.Split('.')[^1] == shortName) == 1 ? shortName : module.Id;
            entries.Add((name, Relative(project.Root, ProjectPath(project, module.Id)), ModuleGuid(module.Id), cppType, folder, true));
        }

        foreach (var tool in project.Tools.Order(StringComparer.Ordinal))
        {
            entries.Add((
                Path.GetFileNameWithoutExtension(tool),
                Relative(project.Root, tool),
                Id("tool:" + Path.GetRelativePath(project.Root, tool).Replace('\\', '/')),
                csType,
                "Tools",
                false));
        }

        foreach (var entry in entries)
        {
            folders.Add(entry.Folder);
            if (entry.Folder.Contains('/'))
            {
                folders.Add(entry.Folder.Split('/')[0]);
            }
        }

        var text = new StringBuilder();
        text.AppendLine("Microsoft Visual Studio Solution File, Format Version 12.00");
        text.AppendLine("# Visual Studio Version 18");
        text.AppendLine("VisualStudioVersion = 18.0.0.0");
        text.AppendLine("MinimumVisualStudioVersion = 10.0.40219.1");

        void Entry(string type, string name, string path, string guid, string? solutionItem = null)
        {
            text.AppendLine($"Project(\"{type}\") = \"{name}\", \"{path}\", \"{guid}\"");
            if (solutionItem is not null)
            {
                text.AppendLine("    ProjectSection(SolutionItems) = preProject");
                text.AppendLine($"        {solutionItem} = {solutionItem}");
                text.AppendLine("    EndProjectSection");
            }

            text.AppendLine("EndProject");
        }

        foreach (var folder in folders)
        {
            Entry(folderType, folder.Split('/')[^1], folder.Split('/')[^1], Id("folder:" + folder),
                folder == owner ? "libe.project.json" : null);
        }

        foreach (var entry in entries.OrderBy(entry => entry.Guid == ModuleGuid(project.Target.EntryModule) ? 0 : 1))
        {
            Entry(entry.Type, entry.Name, entry.Path, entry.Guid);
        }

        text.AppendLine("Global");
        text.AppendLine("    GlobalSection(SolutionConfigurationPlatforms) = preSolution");
        foreach (var c in project.Configurations)
        {
            text.AppendLine($"        {c.Name}|x64 = {c.Name}|x64");
        }

        text.AppendLine("    EndGlobalSection");
        text.AppendLine("    GlobalSection(ProjectConfigurationPlatforms) = postSolution");
        foreach (var entry in entries)
        {
            foreach (var c in project.Configurations)
            {
                var configuration = $"{c.Name}|{(entry.Native ? "x64" : "Any CPU")}";
                text.AppendLine($"        {entry.Guid}.{c.Name}|x64.ActiveCfg = {configuration}");
                text.AppendLine($"        {entry.Guid}.{c.Name}|x64.Build.0 = {configuration}");
            }
        }

        text.AppendLine("    EndGlobalSection");
        text.AppendLine("    GlobalSection(NestedProjects) = preSolution");
        foreach (var folder in folders.Where(f => f.Contains('/')))
        {
            text.AppendLine($"        {Id("folder:" + folder)} = {Id("folder:" + folder.Split('/')[0])}");
        }

        foreach (var entry in entries)
        {
            text.AppendLine($"        {entry.Guid} = {Id("folder:" + entry.Folder)}");
        }

        text.AppendLine("    EndGlobalSection");
        text.AppendLine("EndGlobal");
        return text.ToString();
    }
}
