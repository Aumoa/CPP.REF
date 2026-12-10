using System.Security.Cryptography;
using System.Text;
using System.Xml.Linq;
using BuildTool.ProjectModel;
using BuildTool.Execution;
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

    private static string ProjectFilePath(string directory, string path)
    {
        var relative = Relative(directory, path);
        return Path.IsPathRooted(relative) ? relative : "$(MSBuildThisFileDirectory)" + relative;
    }

    private static string ProjectPath(EvaluatedProject project, string module) =>
        Path.Combine(project.Root, "Artifacts", "Projects", project.Target.Name, module, module + ".vcxproj");

    private static string ModuleGuid(string id) => Id("module:" + id);

    private static bool IsExecutable(EvaluatedProject project, string id) =>
        project.Target.OutputKind != TargetOutputKind.StaticLibrary &&
        string.Equals(project.Target.EntryModule, id, StringComparison.OrdinalIgnoreCase);

    private static bool IsStartup(EvaluatedProject project, string id) =>
        string.Equals(project.Target.StartupModule ?? project.Target.EntryModule, id, StringComparison.OrdinalIgnoreCase);

    private static bool HasNativeProject(EvaluatedModule module) => !module.IsThirdParty || !module.Sources.IsEmpty;

    private static string DisplayName(EvaluatedProject project, EvaluatedModule module)
    {
        if (module.IsThirdParty)
        {
            return module.Id["ThirdParty.".Length..];
        }

        var shortName = module.Id.Split('.')[^1];
        return project.Configurations[0].Modules.Values.Count(value =>
            !value.IsThirdParty && value.Id.Split('.')[^1] == shortName) == 1 ? shortName : module.Id;
    }

    public static string Generate(EvaluatedProject project)
    {
        ManagedProjectGenerator.Generate(project);
        // Prepare everything before replacing IDE files. Invalid graphs leave the previous solution intact.
        var outputs = new SortedDictionary<string, string>(StringComparer.Ordinal);
        foreach (var (owner, root, path) in AssetProjects(project))
        {
            outputs.Add(path, AssetProject(project, owner, root, path));
        }

        foreach (var module in project.Configurations[0].Modules.Values.Where(HasNativeProject).OrderBy(m => m.Id, StringComparer.Ordinal))
        {
            var path = ProjectPath(project, module.Id);
            outputs.Add(path, NativeProject(project, module.Id));
            outputs.Add(path + ".filters", Filters(project, module.Id));
        }

        var solution = Path.Combine(project.Root, project.Manifest.Name + ".slnx");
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

    private static IEnumerable<(string Owner, string Root, string Path)> AssetProjects(EvaluatedProject project)
    {
        string ProjectFile(string owner) => Path.Combine(project.Root, "Artifacts", "Projects", project.Target.Name,
            "Assets", owner, owner + ".Assets.csproj");

        // Include an empty/missing Assets folder too: the glob picks up its first file without regeneration.
        yield return (project.Manifest.Owner.ToString(), project.Root, ProjectFile(project.Manifest.Owner.ToString()));
        if (project.EngineRoot is { } engineRoot)
        {
            yield return ("Engine", engineRoot, ProjectFile("Engine"));
        }
    }

    private static string AssetProject(EvaluatedProject project, string owner, string root, string path)
    {
        static XElement Property(string name, string value) => new(name, value);
        var assets = Relative(Path.GetDirectoryName(path)!, Path.Combine(root, "Assets")) + "\\**\\*";
        var intermediate = Path.Combine(project.Root, "Artifacts", "Obj", "AssetProjects", project.Target.Name, owner)
            .Replace('\\', '/') + "/";

        return new XElement("Project",
            new XElement("PropertyGroup",
                Property("ImportDirectoryBuildProps", "false"), Property("ImportDirectoryBuildTargets", "false"),
                Property("BaseIntermediateOutputPath", intermediate), Property("MSBuildProjectExtensionsPath", intermediate)),
            new XElement("Import", new XAttribute("Project", "Sdk.props"), new XAttribute("Sdk", "Microsoft.NET.Sdk")),
            new XElement("PropertyGroup",
                Property("TargetFramework", "net11.0"), Property("EnableDefaultItems", "false"),
                Property("Configurations", string.Join(';', Enum.GetNames<BuildConfiguration>())),
                Property("Platforms", "AnyCPU"), Property("IsPackable", "false"), Property("IsPublishable", "false")),
            new XElement("ItemGroup",
                new XElement("None", new XAttribute("Include", assets),
                    Property("Link", "%(RecursiveDir)%(Filename)%(Extension)"),
                    Property("CopyToOutputDirectory", "Never"), Property("CopyToPublishDirectory", "Never"))),
            new XElement("Import", new XAttribute("Project", "Sdk.targets"), new XAttribute("Sdk", "Microsoft.NET.Sdk")),
            // Browsing only, even when explicitly built from the project's context menu.
            new[]
            {
                "Build", "Rebuild", "Clean",
            }.Select(name => new XElement("Target", new XAttribute("Name", name))))
            .ToString() + "\n";
    }

    private sealed record NativeItem(string Kind, string Path, string Filter);

    private static NativeItem[] NativeItems(EvaluatedProject project, string id)
    {
        var items = project.Configurations.SelectMany(configuration =>
        {
            var module = configuration.Modules[id];

            string Filter(string path) =>
                Win(Path.GetDirectoryName(Path.GetRelativePath(module.Directory, path)) ?? "");

            var tests = module.TestDirectories.Where(Directory.Exists)
                .SelectMany(testDirectory => Directory.EnumerateFiles(testDirectory, "*", new EnumerationOptions
                {
                    RecurseSubdirectories = true,
                    AttributesToSkip = FileAttributes.ReparsePoint,
                })).ToArray();
            var testSources = tests.Where(path => new[]
            {
                ".c", ".cpp", ".cc", ".cxx", ".mm",
            }.Contains(Path.GetExtension(path), StringComparer.OrdinalIgnoreCase));
            var testHeaders = tests.Where(path => new[]
            {
                ".h", ".hpp", ".inl", ".inc",
            }.Contains(Path.GetExtension(path), StringComparer.OrdinalIgnoreCase));

            var publicSources = module.PublicIncludes.Where(Directory.Exists)
                .Where(path => !Path.GetRelativePath(project.Root, path).StartsWith("Artifacts" + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase))
                .SelectMany(path => Directory.EnumerateFiles(path, "*", new EnumerationOptions
                {
                    RecurseSubdirectories = true,
                    AttributesToSkip = FileAttributes.ReparsePoint,
                })).Where(path => new[]
                {
                    ".c", ".cpp", ".cc", ".cxx", ".mm",
                }.Contains(Path.GetExtension(path), StringComparer.OrdinalIgnoreCase));

            return module.Sources.Concat(testSources).Concat(publicSources).Select(path => new NativeItem("ClCompile", path, Filter(path)))
                .Concat(module.Headers.Concat(testHeaders).Select(path => new NativeItem("ClInclude", path, Filter(path))))
                .Concat(module.Definition.Shaders.Select(shader => new NativeItem("None",
                    Path.GetFullPath(shader.Source, module.Directory), "Shaders")))
                .Concat(module.IsThirdParty ? module.SolutionFiles.Select(path => new NativeItem(
                    Path.GetExtension(path).ToLowerInvariant() switch
                    {
                        ".c" or ".cpp" or ".cc" or ".cxx" => "ClCompile",
                        ".h" or ".hpp" or ".inl" or ".inc" => "ClInclude",
                        _ => "None",
                    }, path, Filter(path))) : [])
                .Append(new("None", module.RulesPath, ""));
        });

        return items
            .Concat(project.Targets
                .Where(target => string.Equals(target.EntryModule, id, StringComparison.OrdinalIgnoreCase))
                .Select(target => new NativeItem("None", target.FilePath, "")))
            .Where(item =>
            {
                var relative = Path.GetRelativePath(project.Root, item.Path);
                return !relative.Equals("Artifacts", StringComparison.OrdinalIgnoreCase) &&
                    !relative.StartsWith("Artifacts" + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase);
            })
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
                E("ProjectName", project.Configurations[0].Modules[id].IsThirdParty
                    ? DisplayName(project, project.Configurations[0].Modules[id]) : id),
                E("RootNamespace", project.Manifest.Name),
                E("BuildProjectReferences", "false"),
                E("WindowsTargetPlatformVersion", "10.0")),
            E("PropertyGroup",
                E("Configuration", A("Condition", "'$(Configuration)' == ''"), "Development"),
                E("Platform", A("Condition", "'$(Platform)' == ''"), "x64")),
            E("Import", A("Project", @"$(VCTargetsPath)\Microsoft.Cpp.Default.props")));

        foreach (var configuration in project.Configurations)
        {
            xml.Add(E("PropertyGroup", A("Label", "Configuration"), A("Condition", Condition(configuration.Name)),
                E("ConfigurationType", "Makefile"),
                E("PlatformToolset", "v145"),
                E("UseDebugLibraries", configuration.Name == BuildConfiguration.Debug ? "true" : "false"),
                E("CharacterSet", "Unicode")));
        }

        xml.Add(E("Import", A("Project", @"$(VCTargetsPath)\Microsoft.Cpp.props")));

        foreach (var configuration in project.Configurations)
        {
            var module = configuration.Modules[id];
            var debug = configuration.Name == BuildConfiguration.Debug;
            var compile = ModuleSettings.For(configuration, module);
            var includes = compile.Includes.Select(path => ProjectFilePath(directory, path));
            var defines = compile.Definitions;
            var forcedInclude = compile.ForcedInclude is { } header
                ? ProjectFilePath(directory, header) : "";

            string Output(string kind) => "$(MSBuildThisFileDirectory)" + Relative(directory,
                Path.Combine(project.Root, "Artifacts", kind, project.Target.Name, project.Platform, project.Architecture,
                    configuration.Name.ToString(), id)) + "\\";

            xml.Add(E("PropertyGroup", A("Condition", Condition(configuration.Name)),
                E("OutDir", Output("Bin")),
                // Visual Studio holds logs/tracking files open while NMake invokes BuildTool clean/rebuild.
                E("IntDir", "$(MSBuildThisFileDirectory)" + Relative(directory,
                    Path.Combine(project.Root, "Artifacts", "Obj", "VisualStudio", project.Target.Name,
                        project.Platform, project.Architecture, configuration.Name.ToString(), id)) + "\\"),
                E("TargetName", id)));
            var toolProject = Path.Combine(project.EngineRoot ?? project.Root, "Source", "Tools", "BuildTool", "BuildTool.csproj");
            var toolConfiguration = debug ? "Debug" : "Release";
            var tool = File.Exists(toolProject)
                ? $"dotnet run --project \"{toolProject}\" --configuration {toolConfiguration} --no-launch-profile --"
                : $"dotnet \"{typeof(VisualStudioGenerator).Assembly.Location}\"";
            var isStartup = IsStartup(project, id);
            var isExecutable = IsExecutable(project, id);
            string Command(string operation) => tool + $" {operation} --project \"{project.ManifestPath}\" --target {project.Target.Name}" +
                (project.EngineManifestPath is { } engine ? $" --engine \"{engine}\"" : "") +
                " --platform Windows --architecture x64 --configuration $(Configuration)" +
                (isStartup || string.Equals(id, project.Target.EntryModule, StringComparison.OrdinalIgnoreCase) ? "" : $" --module {id}");
            var launchesEditor = project.OpensGameProject && (isStartup || isExecutable);
            var outputModule = launchesEditor ? project.Configurations[0].Modules[project.Target.EntryModule].Id : id;
            var binaryRoot = Path.Combine(project.Root, "Artifacts", "Bin", project.Target.Name, "Windows", "x64",
                configuration.Name.ToString());
            var binary = Path.Combine(binaryRoot, outputModule, outputModule + (launchesEditor || isExecutable ? ".exe" : ".lib"));
            if (!launchesEditor && configuration.IsNativeGameModule(id))
            {
                binary = NativeBuilder.GameModulePointer(binaryRoot, id);
            }
            var debugger = launchesEditor
                ? new[]
                {
                    E("LocalDebuggerCommand", binary),
                    E("LocalDebuggerCommandArguments", $"--project \"{project.ManifestPath}\""),
                    E("LocalDebuggerWorkingDirectory", project.Root),
                    E("DebuggerFlavor", "WindowsLocalDebugger"),
                }
                : Array.Empty<XElement>();
            xml.Add(E("PropertyGroup", A("Condition", Condition(configuration.Name)),
                debugger,
                E("NMakeBuildCommandLine", Command("build")),
                E("NMakeReBuildCommandLine", Command("rebuild")),
                E("NMakeCleanCommandLine", Command("clean")),
                E("NMakeOutput", !launchesEditor && module.Sources.IsEmpty && !module.Definition.GenerateReflection ? "" : binary),
                E("NMakeIncludeSearchPath", string.Join(';', includes)),
                E("NMakeForcedIncludes", forcedInclude),
                E("NMakePreprocessorDefinitions", string.Join(';', defines.Prepend(debug ? "_DEBUG" : "NDEBUG")) + ";UNICODE;_UNICODE"),
                E("NMakeIntelliSenseOptions", "/std:c++23 /permissive- /Zc:__cplusplus /utf-8")));
            var settings = E("ItemDefinitionGroup", A("Condition", Condition(configuration.Name)),
                E("ClCompile",
                    E("AdditionalIncludeDirectories", string.Join(';', includes) + ";%(AdditionalIncludeDirectories)"),
                    E("ForcedIncludeFiles", forcedInclude),
                    E("PreprocessorDefinitions", string.Join(';', defines.Prepend(debug ? "_DEBUG" : "NDEBUG")) + ";%(PreprocessorDefinitions)"),
                    E("LanguageStandard", "stdcpp23"),
                    E("LanguageStandard_C", "stdc17"),
                    E("DisableSpecificWarnings", string.Join(';', compile.DisabledWarnings) + ";%(DisableSpecificWarnings)"),
                    E("ConformanceMode", "true"),
                    E("WarningLevel", "Level4"),
                    E("ExceptionHandling", "Sync"),
                    E("PrecompiledHeader", "NotUsing"),
                    E("Optimization", compile.Optimize ? "MaxSpeed" : "Disabled"),
                    E("RuntimeLibrary", debug ? "MultiThreadedDebugDLL" : "MultiThreadedDLL"),
                    E("DebugInformationFormat", "OldStyle"),
                    E("AdditionalOptions", "/utf-8 /Zc:__cplusplus %(AdditionalOptions)")));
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

        // Do not emit native ProjectReference items, even with BuildReference=false.
        // Visual Studio uses them to schedule dependency projects before invoking NMake.
        // BuildTool owns the dependency graph; IntelliSense already has its evaluated include paths.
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
        string SolutionPath(string path) => Path.GetRelativePath(project.Root, path).Replace('\\', '/');
        var owner = project.Manifest.Owner.ToString();
        var folders = new SortedDictionary<string, XElement>(StringComparer.Ordinal);
        XElement Folder(string name)
        {
            var path = "/" + name + "/";
            if (!folders.TryGetValue(path, out var folder))
            {
                folder = new XElement("Folder", new XAttribute("Name", path));
                folders.Add(path, folder);
            }

            return folder;
        }

        Folder(owner).Add(new XElement("File", new XAttribute("Path", SolutionPath(project.ManifestPath))));
        if (project.EngineManifestPath is { } engine)
        {
            Folder("Engine").Add(new XElement("File", new XAttribute("Path", SolutionPath(engine))));
        }

        foreach (var (assetOwner, _, path) in AssetProjects(project))
        {
            Folder(assetOwner).Add(new XElement("Project",
                new XAttribute("Path", SolutionPath(path)), new XAttribute("DisplayName", "Assets"),
                new XElement("Platform", new XAttribute("Project", "Any CPU")),
                new XElement("Build", new XAttribute("Project", "false"))));
        }

        var engineTool = project.EngineRoot is { } engineRoot
            ? Path.Combine(engineRoot, "Source", "Tools", "BuildTool", "BuildTool.csproj") : null;
        var buildTool = project.Tools.FirstOrDefault(path => engineTool is null
            ? Path.GetFileName(path) == "BuildTool.csproj"
            : path.Equals(engineTool, StringComparison.OrdinalIgnoreCase));
        foreach (var module in project.Configurations[0].Modules.Values
            .Where(HasNativeProject)
            .OrderBy(module => IsStartup(project, module.Id) ? 0 : 1)
            .ThenBy(module => module.Id, StringComparer.Ordinal))
        {
            var folder = module.IsThirdParty ? "ThirdParty"
                : module.Definition.Role == ModuleRole.Tool ? "Tools" : $"{module.Owner}/{module.Definition.Role}";
            var startup = IsStartup(project, module.Id);
            var name = startup && project.Target.StartupModule is not null ? module.Id : DisplayName(project, module);
            var element = new XElement("Project",
                new XAttribute("Path", SolutionPath(ProjectPath(project, module.Id))),
                new XAttribute("DisplayName", name),
                startup ? new XAttribute("DefaultStartup", "true") : null,
                new XElement("Platform", new XAttribute("Project", "x64")));
            if (!startup)
            {
                element.Add(new XElement("Build", new XAttribute("Project", "false")));
            }
            else if (buildTool is not null)
            {
                element.Add(new XElement("BuildDependency", new XAttribute("Project", SolutionPath(buildTool))));
            }

            Folder(folder).Add(element);
        }

        foreach (var module in project.Configurations.SelectMany(configuration => configuration.Modules.Values)
            .Where(module => module.IsThirdParty && !HasNativeProject(module))
            .GroupBy(module => module.Id, StringComparer.OrdinalIgnoreCase)
            .OrderBy(group => group.Key, StringComparer.Ordinal))
        {
            var directory = module.First().Directory;
            foreach (var file in module.SelectMany(value => value.SolutionFiles)
                .Distinct(StringComparer.OrdinalIgnoreCase).Order(StringComparer.Ordinal))
            {
                var relativeDirectory = Path.GetDirectoryName(Path.GetRelativePath(directory, file));
                var folder = "ThirdParty/" + DisplayName(project, module.First());
                if (!string.IsNullOrEmpty(relativeDirectory))
                {
                    folder += "/" + relativeDirectory.Replace('\\', '/');
                }
                Folder(folder).Add(new XElement("File", new XAttribute("Path", SolutionPath(file))));
            }
        }

        foreach (var pair in ManagedProjectModel.Create(project, project.Configurations[0]))
        {
            var folder = pair.Module.Definition.Role == ModuleRole.Tool ? "Tools" : $"{pair.Module.Owner}/{pair.Module.Definition.Role}";
            Folder(folder).Add(new XElement("Project",
                new XAttribute("Path", SolutionPath(ManagedPaths.ProjectPath(project, pair))),
                new XAttribute("DisplayName", pair.AssemblyName + ".Script"),
                new XElement("Platform", new XAttribute("Project", "Any CPU")),
                new XElement("Build", new XAttribute("Project", "false"))));
        }

        foreach (var tool in project.Tools.Order(StringComparer.Ordinal))
        {
            Folder("Tools").Add(new XElement("Project", new XAttribute("Path", SolutionPath(tool)),
                new XElement("Platform", new XAttribute("Project", "Any CPU")),
                new[] { "DebugGame", "Development" }.Select(configuration => new XElement("BuildType",
                    new XAttribute("Solution", configuration + "|*"), new XAttribute("Project", "Release")))));
        }

        return new XElement("Solution",
            new XElement("Configurations",
                project.Configurations.OrderBy(configuration => configuration.Name != BuildConfiguration.Development)
                    .Select(configuration => new XElement("BuildType", new XAttribute("Name", configuration.Name))),
                new XElement("Platform", new XAttribute("Name", "x64"))),
            folders.Values).ToString() + "\n";
    }
}
