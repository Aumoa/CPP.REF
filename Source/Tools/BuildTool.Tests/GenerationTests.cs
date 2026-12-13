using System.Text.Json.Nodes;
using System.Xml.Linq;
using Xunit;
using static BuildTool.Tests.GenerationFixture;

namespace BuildTool.Tests;

public sealed class GenerationTests
{
    private static void AssertAssetProject(GenerationFixture fixture, string owner, string root)
    {
        var solution = XDocument.Load(fixture.SolutionPath);
        var folder = solution.Descendants("Folder").Single(element => (string?)element.Attribute("Name") == $"/{owner}/");
        var assets = Assert.Single(folder.Elements("Project"), element => (string?)element.Attribute("DisplayName") == "Assets");
        Assert.Null(assets.Attribute("DefaultStartup"));
        Assert.Equal("false", (string?)assets.Element("Build")?.Attribute("Project"));
        var path = Path.GetFullPath(assets.Attribute("Path")!.Value, fixture.Root);
        var xml = XDocument.Load(path);
        Assert.Empty(xml.Descendants("Compile"));
        var item = Assert.Single(xml.Descendants("None"));
        var glob = item.Attribute("Include")!.Value;
        Assert.EndsWith("\\**\\*", glob);
        Assert.Equal(Path.Combine(root, "Assets"), Path.GetFullPath(glob[..^5], Path.GetDirectoryName(path)!));
        Assert.Equal("%(RecursiveDir)%(Filename)%(Extension)", item.Element("Link")!.Value);
        Assert.Equal("false", Assert.Single(xml.Descendants("EnableDefaultItems")).Value);
        Assert.Equal(new[]
        {
            "Build", "Rebuild", "Clean",
        }, xml.Descendants("Target").Select(target => target.Attribute("Name")!.Value));
    }

    [Theory]
    [InlineData("Engine", "Runtime")]
    [InlineData("Engine", "Editor")]
    [InlineData("Game", "Runtime")]
    [InlineData("Game", "Editor")]
    public async Task NativeTargetEntryIsTheDefaultStartupInsteadOfItsScriptPair(string owner, string role)
    {
        using var fixture = new GenerationFixture();
        fixture.Manifest["owner"] = owner;
        var core = fixture.Module("CoreObject");
        File.WriteAllText(core, File.ReadAllText(core).Replace("test.CoreObject", "libe.CoreObject"));
        fixture.Module("Entry", "PublicDependencies = [\"libe.CoreObject\"],", role);
        fixture.Module("Other", "PublicDependencies = [\"test.Entry\"],", role);
        fixture.Targets["Targets/Alternate.Target.json"] = Target("Alternate", "test.Other");

        async Task CheckAsync(string target, string module)
        {
            (await fixture.GenerateAsync(target)).AssertSuccess();
            var solution = XDocument.Load(fixture.SolutionPath);
            var startup = Assert.Single(solution.Descendants("Project"),
                project => (string?)project.Attribute("DefaultStartup") == "true");
            Assert.EndsWith($"test.{module}.vcxproj", (string?)startup.Attribute("Path"));
            Assert.Equal($"/{owner}/{role}/", (string?)startup.Parent!.Attribute("Name"));
            Assert.Same(startup, startup.Parent.Elements("Project").First());
            var script = solution.Descendants("Project").Single(project =>
                ((string?)project.Attribute("Path"))?.EndsWith($"test.{module}.Script.csproj", StringComparison.Ordinal) == true);
            Assert.Null(script.Attribute("DefaultStartup"));
            Assert.Equal("false", (string?)script.Element("Build")?.Attribute("Project"));
        }

        await CheckAsync("Test", "Entry");
        await CheckAsync("Alternate", "Other");
    }

    [Fact]
    public async Task UnsupportedMacModuleIsAllowedOnlyOutsideSelectedGraph()
    {
        using var fixture = new GenerationFixture();
        fixture.Module("Entry");
        var unavailable = fixture.Module("Unavailable");
        var rules = File.ReadAllText(unavailable);
        rules = rules.Replace("    public override ModuleDefinition Evaluate", """
                public override IReadOnlyDictionary<string, string> UnsupportedPlatforms =>
                    new Dictionary<string, string> { ["MacOS"] = "test.Unavailable" };

                public override ModuleDefinition Evaluate
            """);
        File.WriteAllText(unavailable, rules);
        (await fixture.GenerateAsync("Test", "--platform", "MacOS", "--architecture", "arm64")).AssertSuccess();
        fixture.Module("Entry", "PrivateDependencies = [\"test.Unavailable\"],");
        var result = await fixture.GenerateAsync("Test", "--platform", "MacOS", "--architecture", "arm64");
        Assert.NotEqual(0, result.ExitCode);
        Assert.Contains("test.Unavailable", result.Output);
        Assert.Contains("does not support platform", result.Output);
    }

    [Fact]
    public async Task FrameworkNamesAreValidated()
    {
        using var fixture = new GenerationFixture();
        fixture.Module("Entry", "Frameworks = [\"../Invalid\"],");
        (await fixture.GenerateAsync("Test", "--platform", "MacOS", "--architecture", "arm64"))
            .AssertFailure("invalid framework name");
    }

    [Fact]
    public async Task GenerationIsStableAndUsesConfigurationContext()
    {
        using var fixture = new GenerationFixture();
        fixture.Module("Entry", "PrivateDefinitions = context.Configuration == BuildConfiguration.Debug ? [\"ENTRY_DEBUG\"] : [\"ENTRY_RELEASE\"],");
        fixture.Module("Unused");
        (await fixture.GenerateAsync()).AssertSuccess();
        Assert.False(File.Exists(fixture.ProjectPath("Unused")));
        Assert.False(File.Exists(Path.ChangeExtension(fixture.SolutionPath, ".sln")));

        var files = Directory.GetFiles(Path.Combine(fixture.Root, "Artifacts", "Projects"), "*", SearchOption.AllDirectories)
            .Append(fixture.SolutionPath)
            .ToArray();
        var before = files.ToDictionary(path => path, path => (File.ReadAllText(path), File.GetLastWriteTimeUtc(path)));
        (await fixture.GenerateAsync()).AssertSuccess();
        foreach (var path in files)
        {
            Assert.Equal(before[path], (File.ReadAllText(path), File.GetLastWriteTimeUtc(path)));
        }

        var groups = fixture.Project("Entry").Root!.Elements(Ns + "ItemDefinitionGroup").ToArray();
        Assert.Contains("ENTRY_DEBUG", groups[0].Element(Ns + "ClCompile")!.Element(Ns + "PreprocessorDefinitions")!.Value);
        Assert.Contains("ENTRY_RELEASE", groups[1].Element(Ns + "ClCompile")!.Element(Ns + "PreprocessorDefinitions")!.Value);
        Assert.Equal("stdcpp23", groups[0].Element(Ns + "ClCompile")!.Element(Ns + "LanguageStandard")!.Value);
        var solution = File.ReadAllText(fixture.SolutionPath);
        Assert.Contains("Name=\"/Engine/Runtime/\"", solution);
        Assert.DoesNotContain("Name=\"/Engine/Editor/\"", solution);
        AssertAssetProject(fixture, "Engine", fixture.Root);
    }

    [Fact]
    public async Task SolutionMapsToolsAndBootstrapsBuildToolBeforeTheNativeTarget()
    {
        using var fixture = new GenerationFixture();
        fixture.Module("Entry");
        var tool = Path.Combine(fixture.Root, "Source", "Tools", "BuildTool", "BuildTool.csproj");
        Directory.CreateDirectory(Path.GetDirectoryName(tool)!);
        File.WriteAllText(tool, "<Project />");
        (await fixture.GenerateAsync()).AssertSuccess();

        var solution = XDocument.Load(fixture.SolutionPath);
        var entry = solution.Descendants("Project")
            .Single(element => ((string?)element.Attribute("Path"))?.EndsWith("test.Entry.vcxproj", StringComparison.Ordinal) == true);
        const string toolPath = "Source/Tools/BuildTool/BuildTool.csproj";
        Assert.Equal(toolPath, (string?)Assert.Single(entry.Elements("BuildDependency")).Attribute("Project"));
        var tools = solution.Root!.Elements("Folder").Single(folder => (string?)folder.Attribute("Name") == "/Tools/");
        var toolProject = Assert.Single(tools.Elements("Project"));
        Assert.Equal(toolPath, (string?)toolProject.Attribute("Path"));
        Assert.Equal("Any CPU", (string?)toolProject.Element("Platform")?.Attribute("Project"));
        Assert.Empty(entry.Elements("Build"));
    }

    [Fact]
    public async Task IdeIntermediateDirectoriesAreIsolatedFromNativeCleanPartitions()
    {
        using var fixture = new GenerationFixture();
        fixture.Module("Leaf");
        fixture.Module("Entry", "PrivateDependencies = [\"test.Leaf\"],");
        (await fixture.GenerateAsync()).AssertSuccess();
        var paths = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var module in new[]
        {
            "Entry", "Leaf"
        })
        {
            var directory = Path.GetDirectoryName(fixture.ProjectPath(module))! + Path.DirectorySeparatorChar;
            var groups = fixture.Project(module).Descendants(Ns + "PropertyGroup")
                .Where(group => group.Element(Ns + "IntDir") is not null).ToArray();
            var configurations = Enum.GetNames<BuildTool.Rules.BuildConfiguration>();
            Assert.Equal(configurations.Length, groups.Length);
            foreach (var group in groups)
            {
                var configuration = configurations.Single(name =>
                    group.Attribute("Condition")!.Value.Contains($"'{name}|x64'", StringComparison.Ordinal));
                string Resolve(string name) => Path.GetFullPath(group.Element(Ns + name)!.Value
                    .Replace("$(MSBuildThisFileDirectory)", directory).Replace('\\', Path.DirectorySeparatorChar));
                var intermediate = Resolve("IntDir");
                var expected = Path.Combine(fixture.Root, "Artifacts", "Obj", "VisualStudio", "Test", "Windows", "x64", configuration, "test." + module);
                Assert.Equal(Path.TrimEndingDirectorySeparator(expected), Path.TrimEndingDirectorySeparator(intermediate));
                Assert.True(paths.Add(intermediate));
                Assert.Equal(Path.Combine(fixture.Root, "Artifacts", "Bin", "Test", "Windows", "x64", configuration, "test." + module),
                    Path.TrimEndingDirectorySeparator(Resolve("OutDir")));
            }
        }
    }

    [Fact]
    public async Task IdeItemsAreUnconditionalUniqueAndMatchFilters()
    {
        using var fixture = new GenerationFixture();
        fixture.Module("Leaf");
        fixture.Module("Entry", """
            PrivateDependencies = ["test.Leaf"],
            SourceDirectories = context.Configuration == BuildConfiguration.Debug ? ["Private", "DebugOnly"] : ["Private"],
            """);
        var debugDirectory = Path.Combine(fixture.Root, "Source", "Runtime", "Entry", "DebugOnly");
        Directory.CreateDirectory(debugDirectory);
        File.WriteAllText(Path.Combine(debugDirectory, "Debug.cpp"), "int debugOnly = 0;\n");
        (await fixture.GenerateAsync()).AssertSuccess();

        var project = fixture.Project("Entry");
        var filters = fixture.Filters("Entry");
        var kinds = new[]
        {
            "ClCompile", "ClInclude", "None", "ProjectReference",
        };
        var projectItems = new List<(string Kind, string Path)>();
        foreach (var group in project.Root!.Elements(Ns + "ItemGroup"))
        {
            foreach (var item in group.Elements().Where(item => kinds.Contains(item.Name.LocalName)))
            {
                Assert.Null(group.Attribute("Condition"));
                Assert.Null(item.Attribute("Condition"));
                projectItems.Add((item.Name.LocalName, (string)item.Attribute("Include")!));
            }
        }

        Assert.Equal(projectItems.Count, projectItems.Distinct().Count());
        var filteredItems = filters.Root!.Elements(Ns + "ItemGroup").Elements()
            .Where(item => item.Name.LocalName != "Filter")
            .Select(item => (Kind: item.Name.LocalName, Path: (string)item.Attribute("Include")!));
        Assert.Equal(
            projectItems.Where(item => item.Kind != "ProjectReference").OrderBy(item => item).ToArray(),
            filteredItems.OrderBy(item => item).ToArray());
        Assert.Contains(projectItems, item => item.Path.EndsWith("Entry.Module.cs"));
        Assert.Contains(projectItems, item => item.Path.EndsWith("Test.Target.json"));
        Assert.DoesNotContain(projectItems, item => item.Path.EndsWith("TestEngine.libeproj"));
        var definitions = Items(filters, "None").ToArray();
        Assert.Equal(2, definitions.Length);
        Assert.All(definitions, item => Assert.Null(item.Element(Ns + "Filter")));
        Assert.DoesNotContain(Items(filters, "Filter"), item => (string?)item.Attribute("Include") == "Build");

        var debugSource = Items(project, "ClCompile").Single(item => ((string)item.Attribute("Include")!).EndsWith("Debug.cpp"));
        var exclusions = debugSource.Elements(Ns + "ExcludedFromBuild").ToArray();
        Assert.Equal(3, exclusions.Length);
        Assert.All(exclusions, exclusion =>
        {
            Assert.DoesNotContain("'Debug|x64'", (string)exclusion.Attribute("Condition")!);
            Assert.Equal("true", exclusion.Value);
        });
    }

    [Fact]
    public async Task ExplicitPathsShowAuthoredInputsAndExcludeTestAndGeneratedSourcesFromBuilds()
    {
        using var fixture = new GenerationFixture();
        var rule = fixture.Module("Entry", """
            Shaders = [new("Shader.hlsl", "Main", "vs_6_0", "Vertex")],
            """);
        var text = File.ReadAllText(rule)
            .Replace("PublicIncludePaths = [\"Public\"]", "PublicIncludePaths = [\"Api\"]")
            .Replace("TestPaths = [\"Tests\"]", "TestPaths = [\"Checks\"]");
        File.WriteAllText(rule, text);
        var module = Path.GetDirectoryName(rule)!;
        var api = Path.Combine(module, "Api");
        Directory.CreateDirectory(api);
        File.WriteAllText(Path.Combine(api, "Template.inc"), "// public include");
        File.WriteAllText(Path.Combine(api, "Template.cpp"), "// public implementation include");
        File.WriteAllText(Path.Combine(module, "Shader.hlsl"), "// shader fixture");
        var tests = Path.Combine(module, "Checks", "Nested");
        Directory.CreateDirectory(tests);
        File.WriteAllText(Path.Combine(tests, "Check.cpp"), "int main()\n{\n    return 0;\n}\n");
        File.WriteAllText(Path.Combine(tests, "Helper.h"), "#pragma once");
        (await fixture.GenerateAsync()).AssertSuccess();
        var beforeProject = File.ReadAllText(fixture.ProjectPath("Entry"));
        var beforeFilters = File.ReadAllText(fixture.ProjectPath("Entry") + ".filters");

        foreach (var configuration in new[]
        {
            "Debug", "Release",
        })
        {
            var generated = Path.Combine(fixture.Root, "Artifacts", "Obj", "Test", "Windows", "x64", configuration, "test.Entry", "Shaders");
            Directory.CreateDirectory(generated);
            File.WriteAllText(Path.Combine(generated, "Vertex.generated.h"), "// generated");
        }
        (await fixture.GenerateAsync()).AssertSuccess();
        Assert.Equal(beforeProject, File.ReadAllText(fixture.ProjectPath("Entry")));
        Assert.Equal(beforeFilters, File.ReadAllText(fixture.ProjectPath("Entry") + ".filters"));
        var project = fixture.Project("Entry");
        foreach (var name in new[]
        {
            "Template.cpp", "Check.cpp",
        })
        {
            var source = Assert.Single(Items(project, "ClCompile"), item => ((string)item.Attribute("Include")!).EndsWith(name));
            var exclusions = source.Elements(Ns + "ExcludedFromBuild").ToArray();
            Assert.Equal(4, exclusions.Length);
            Assert.All(exclusions, exclusion => Assert.Equal("true", exclusion.Value));
        }
        Assert.Contains("Api", CompileSetting(project, "AdditionalIncludeDirectories"));
        Assert.Contains(Items(project, "ClInclude"), item => ((string)item.Attribute("Include")!).EndsWith("Template.inc"));
        Assert.Contains(Items(project, "ClInclude"), item => ((string)item.Attribute("Include")!).EndsWith("Helper.h"));
        Assert.DoesNotContain("Vertex.generated.h", beforeProject);
        Assert.DoesNotContain("Vertex.generated.h", beforeFilters);
        Assert.Contains(Items(fixture.Filters("Entry"), "ClCompile"), item =>
            ((string)item.Attribute("Include")!).EndsWith("Check.cpp") && item.Element(Ns + "Filter")!.Value == @"Checks\Nested");
    }

    [Fact]
    public async Task TargetsAttachOnlyToTheirEntryModules()
    {
        using var fixture = new GenerationFixture();
        fixture.Module("Shared");
        fixture.Module("Entry", "PrivateDependencies = [\"test.Shared\"],");
        fixture.Module("Editor", "PrivateDependencies = [\"test.Shared\"],", "Editor");
        fixture.Targets["Targets/Alternate.Target.json"] = Target("Alternate", "test.Entry");
        fixture.Targets["Targets/Editor.Target.json"] = Target("Editor", "test.Editor");
        (await fixture.GenerateAsync()).AssertSuccess();

        var entryPaths = DefinitionPaths(fixture.Project("Entry"));
        Assert.Equal(3, entryPaths.Length);
        Assert.Contains(entryPaths, path => path.EndsWith("Test.Target.json"));
        Assert.Contains(entryPaths, path => path.EndsWith("Alternate.Target.json"));
        Assert.EndsWith("Shared.Module.cs", Assert.Single(DefinitionPaths(fixture.Project("Shared"))));
        var solution = File.ReadAllText(fixture.SolutionPath);
        Assert.Single(XDocument.Parse(solution).Descendants("File"));
        Assert.Equal("TestEngine.libeproj", (string?)XDocument.Parse(solution).Descendants("File").Single().Attribute("Path"));
        Assert.Contains("TestEngine.libeproj", OwnerSection(solution, "Engine"));
        Assert.DoesNotContain("test.Editor.vcxproj", solution);

        (await fixture.GenerateAsync("Editor")).AssertSuccess();
        var editorPaths = DefinitionPaths(fixture.Project("Editor", "Editor"));
        Assert.Equal(2, editorPaths.Length);
        Assert.Contains(editorPaths, path => path.EndsWith("Editor.Target.json"));
        Assert.DoesNotContain("test.Entry.vcxproj", File.ReadAllText(fixture.SolutionPath));
    }

    [Fact]
    public async Task InvalidTargetFilesPreservePreviousSolution()
    {
        using var fixture = new GenerationFixture();
        fixture.Module("Entry");
        File.WriteAllText(fixture.SolutionPath, "previous solution");
        var definition = fixture.Targets["Targets/Test.Target.json"];
        definition["typo"] = true;
        (await fixture.GenerateAsync()).AssertFailure("typo");
        definition.Remove("typo");
        definition["schemaVersion"] = 99;
        (await fixture.GenerateAsync()).AssertFailure("Unsupported target schemaVersion");
        definition["schemaVersion"] = 1;

        definition["entryModule"] = "test.Unknown";
        (await fixture.GenerateAsync()).AssertFailure("Unknown target entry");
        definition["entryModule"] = "test.Entry";
        fixture.Targets["Targets/Other.Target.json"] = (JsonObject)definition.DeepClone();
        (await fixture.GenerateAsync()).AssertFailure("Duplicate target names");
        Assert.Equal("previous solution", File.ReadAllText(fixture.SolutionPath));
        Assert.False(File.Exists(fixture.ProjectPath("Entry")));
    }

    [Fact]
    public async Task GameManifestAppearsUnderGameFolder()
    {
        using var fixture = new GenerationFixture();
        fixture.Module("Entry");
        fixture.Manifest["owner"] = "Game";
        (await fixture.GenerateAsync()).AssertSuccess();

        var solution = File.ReadAllText(fixture.SolutionPath);
        Assert.Contains("TestEngine.libeproj", OwnerSection(solution, "Game"));
        Assert.DoesNotContain("Name=\"/Engine/\"", solution);
    }

    [Fact]
    public async Task NewGameBootstrapsEditorPlayerAndServerTargets()
    {
        using var fixture = new GenerationFixture();
        fixture.CopyEngineRuntime();
        fixture.CopyEngineEditor("EditorEngine");
        fixture.Targets.Clear();
        fixture.Targets["Targets/Core.Target.json"] = GenerationFixture.Target("Core", "libe.Core");
        var engine = fixture.WriteDefinitions();
        var directory = Path.Combine(fixture.Root, "External Game");
        var manifest = Path.Combine(directory, "Sample.libeproj");
        using var log = new StringWriter();

        async Task<CommandResult> Run(params string[] args)
        {
            log.GetStringBuilder().Clear();
            var exitCode = await Program.RunAsync(args, log, log, default);
            return new(exitCode, log.ToString());
        }

        Task<CommandResult> Generate(string project) => Run("generate", "--project", project,
            "--engine", engine, "--target", "Sample", "--platform", "Windows", "--architecture", "x64");

        (await Run("init", "--project", directory, "--name", "Sample")).AssertSuccess();
        var powershellScript = Path.Combine(directory, "Scripts", "GenerateProjects.ps1");
        var shellScript = Path.Combine(directory, "Scripts", "GenerateProjects.sh");
        var script = File.ReadAllText(powershellScript);
        Assert.Contains("Sample.libeproj", script);
        Assert.StartsWith("#!/usr/bin/env bash\n", File.ReadAllText(shellScript));
        Assert.DoesNotContain('\r', File.ReadAllText(shellScript));
        (await Run("init", "--project", directory, "--name", "Sample")).AssertFailure("new or empty directory");
        Assert.Equal(script, File.ReadAllText(powershellScript));

        var legacy = Path.Combine(directory, "libe.project.json");
        File.Move(manifest, legacy);
        (await Generate(directory)).AssertFailure("No project manifest");
        (await Generate(legacy)).AssertFailure("Expected a project directory or *.libeproj");
        File.Move(legacy, manifest);
        (await Generate(directory)).AssertSuccess();

        var solutionPath = Path.Combine(directory, "Sample.slnx");
        Assert.Contains("Sample.libeproj", OwnerSection(File.ReadAllText(solutionPath), "Game"));
        var startup = Assert.Single(XDocument.Load(solutionPath).Descendants("Project"),
            project => (bool?)project.Attribute("DefaultStartup") == true);
        Assert.EndsWith("Sample.Game.vcxproj", (string)startup.Attribute("Path")!);
        Assert.Equal("SamplePlayer", ProjectModel.Manifest.Load(manifest).PlayerTarget);
        (await Run("generate", "--project", manifest, "--engine", engine, "--target", "SamplePlayer",
            "--platform", "Windows", "--architecture", "x64", "--ide", "plan")).AssertSuccess();
        (await Run("generate", "--project", manifest, "--engine", engine, "--target", "SampleServer",
            "--platform", "Linux", "--architecture", "x64", "--ide", "plan")).AssertSuccess();
        var server = File.ReadAllText(Path.Combine(directory, "Artifacts", "Projects", "SampleServer",
            "Linux", "x64", "Debug", "build-plan.json"));
        Assert.Contains("LIBE_SERVER=1", server);
        Assert.Contains("Launch/Entry/Console/Main.cpp", server);
        Assert.DoesNotContain("libe.RenderCore", server);
        Assert.DoesNotContain("LinuxPlatformApplication.cpp", server);
        Assert.DoesNotContain("X11", server);
        var scriptProject = Path.Combine(directory, "Artifacts", "Generated", "Bindings", "SampleServer",
            "Linux", "x64", "Projects", "Sample.Game", "Sample.Game.Script.csproj");
        Assert.Contains("LIBE_SERVER", File.ReadAllText(scriptProject));
        File.Copy(manifest, Path.Combine(directory, "Other.libeproj"));
        (await Generate(directory)).AssertFailure("Multiple project manifests");
        (await Generate(manifest)).AssertSuccess();
    }

    [Theory]
    [InlineData(false)]
    [InlineData(true)]
    public async Task GameEditorTargetCombinesProjectRootsAndPassesTheManifestToTheDebugger(bool startFromGame)
    {
        using var engine = new GenerationFixture();
        engine.Module("Entry", role: "Editor");
        engine.Module("EngineRuntime");
        var engineManifest = engine.WriteDefinitions();

        using var game = new GenerationFixture();
        game.Manifest["owner"] = "Game";
        game.Module("Gameplay", """PrivateDependencies = ["test.EngineRuntime"],""");
        game.Targets["Targets/Test.Target.json"]["outputKind"] = "WindowedExecutable";
        game.Targets["Targets/Test.Target.json"]["additionalModules"] = new JsonArray("test.Gameplay");
        if (startFromGame)
        {
            game.Targets["Targets/Test.Target.json"]["startupModule"] = "test.Gameplay";
        }
        var gameManifest = Path.Combine(game.Root, "Game.libeproj");
        File.Move(game.WriteDefinitions(), gameManifest);

        using var log = new StringWriter();
        var exitCode = await Program.RunAsync(
            ["generate", "--project", game.Root, "--engine", startFromGame ? engineManifest : engine.Root,
                "--target", "Test", "--platform", "Windows", "--architecture", "x64"],
            log, log, default);
        Assert.True(exitCode == 0, log.ToString());

        var solution = XDocument.Load(game.SolutionPath);
        var startup = Assert.Single(solution.Descendants("Project"), project => (bool?)project.Attribute("DefaultStartup") == true);
        Assert.Equal(startFromGame ? "/Game/Runtime/" : "/Engine/Editor/", (string?)startup.Parent!.Attribute("Name"));
        Assert.Contains(solution.Descendants("Folder"), folder => (string?)folder.Attribute("Name") == "/Engine/Runtime/");
        Assert.Contains(solution.Descendants("Folder"), folder => (string?)folder.Attribute("Name") == "/Game/Runtime/" &&
            folder.Elements("Project").Any(project => ((string?)project.Attribute("Path"))!.EndsWith("test.Gameplay.vcxproj")));
        AssertAssetProject(game, "Engine", engine.Root);
        AssertAssetProject(game, "Game", game.Root);

        var entry = game.Project("Entry");
        var startProject = startFromGame ? game.Project("Gameplay") : entry;
        if (startFromGame)
        {
            Assert.Equal("test.Gameplay", (string?)startup.Attribute("DisplayName"));
            var editor = Assert.Single(solution.Descendants("Project"), project =>
                ((string?)project.Attribute("Path"))?.EndsWith("test.Entry.vcxproj") == true);
            Assert.Equal("false", (string?)editor.Element("Build")?.Attribute("Project"));
        }
        var commands = startProject.Descendants(Ns + "NMakeBuildCommandLine").ToArray();
        Assert.Equal(4, commands.Length);
        Assert.All(commands, command =>
        {
            Assert.Contains($"--engine \"{engineManifest}\"", command.Value);
            Assert.DoesNotContain("--module", command.Value);
        });
        var debuggerArguments = startProject.Descendants(Ns + "LocalDebuggerCommandArguments").ToArray();
        Assert.Equal(4, debuggerArguments.Length);
        Assert.All(debuggerArguments, value => Assert.Equal($"--project \"{gameManifest}\"", value.Value));
        var executables = startProject.Descendants(Ns + "LocalDebuggerCommand").Select(value => value.Value).ToArray();
        Assert.Equal(4, executables.Length);
        Assert.All(executables, executable => Assert.EndsWith("test.Entry.exe", executable));
        Assert.Equal(executables, startProject.Descendants(Ns + "NMakeOutput").Select(value => value.Value));
    }

    [Fact]
    public async Task PublicDependenciesExportSettingsAndPrivateDependenciesStopPropagation()
    {
        using var fixture = new GenerationFixture();
        fixture.Module("Leaf", """
            PublicDefinitions = ["LEAF_PUBLIC"],
            PrivateDefinitions = ["LEAF_PRIVATE"],
            """);
        var middle = fixture.Module("Middle", """
            PublicDependencies = ["test.Leaf"],
            PublicDefinitions = ["MIDDLE_PUBLIC"],
            """);
        fixture.Module("Hidden", "PublicDefinitions = [\"HIDDEN_PUBLIC\"],");
        fixture.Module("Entry", "PrivateDependencies = [\"test.Middle\", \"test.Hidden\"],");
        (await fixture.GenerateAsync()).AssertSuccess();

        var defines = CompileSetting(fixture.Project("Entry"), "PreprocessorDefinitions");
        Assert.Contains("LEAF_PUBLIC", defines);
        Assert.Contains("MIDDLE_PUBLIC", defines);
        Assert.Contains("HIDDEN_PUBLIC", defines);
        Assert.DoesNotContain("LEAF_PRIVATE", defines);

        File.WriteAllText(middle, File.ReadAllText(middle).Replace("PublicDependencies", "PrivateDependencies"));
        (await fixture.GenerateAsync()).AssertSuccess();
        var project = fixture.Project("Entry");
        Assert.DoesNotContain("LEAF_PUBLIC", CompileSetting(project, "PreprocessorDefinitions"));
        Assert.DoesNotContain("Leaf\\Public", CompileSetting(project, "AdditionalIncludeDirectories"));
        Assert.True(File.Exists(fixture.ProjectPath("Leaf")));
    }

    [Fact]
    public async Task CyclesPreservePreviousSolution()
    {
        using var fixture = new GenerationFixture();
        fixture.Module("Entry", "PrivateDependencies = [\"test.Other\"],");
        fixture.Module("Other", "PrivateDependencies = [\"test.Entry\"],");
        File.WriteAllText(fixture.SolutionPath, "previous solution");
        (await fixture.GenerateAsync()).AssertFailure("cycle");
        Assert.Equal("previous solution", File.ReadAllText(fixture.SolutionPath));
        Assert.False(File.Exists(fixture.ProjectPath("Entry")));
    }

    [Fact]
    public async Task UnknownDependenciesAndRuntimeEditorDependenciesAreRejected()
    {
        using var fixture = new GenerationFixture();
        var entry = fixture.Module("Entry", "PrivateDependencies = [\"test.Missing\"],");
        (await fixture.GenerateAsync()).AssertFailure("unknown dependency");
        fixture.Module("Editor", role: "Editor");
        File.WriteAllText(entry, File.ReadAllText(entry).Replace("test.Missing", "test.Editor"));
        (await fixture.GenerateAsync()).AssertFailure("cannot depend on Editor");

        fixture.Module("Bridge", "PrivateDependencies = [\"test.Editor\"],", "Tool");
        File.WriteAllText(entry, File.ReadAllText(entry).Replace("test.Editor", "test.Bridge"));
        (await fixture.GenerateAsync()).AssertFailure("transitively");
    }

    [Fact]
    public async Task InvalidManifestAndUnsupportedArchitectureAreRejected()
    {
        using var fixture = new GenerationFixture();
        fixture.Module("Entry");
        fixture.Manifest["typo"] = true;
        (await fixture.GenerateAsync()).AssertFailure("typo");
        fixture.Manifest.Remove("typo");
        foreach (var platform in new[] { "Android", "iOS", "iOSSimulator" })
        {
            (await fixture.GenerateAsync("Test", "--platform", platform, "--architecture", "x64")).AssertFailure("arm64");
            (await fixture.GenerateAsync("Test", "--platform", platform)).AssertSuccess();
            Assert.True(File.Exists(Path.Combine(fixture.Root, "Artifacts", "Projects", "Test",
                platform, "arm64", "Debug", "build-plan.json")));
        }

        fixture.Targets["Targets/Test.Target.json"]["entryModule"] = "test.Unknown";
        (await fixture.GenerateAsync()).AssertFailure("Unknown target entry");
    }

    [Fact]
    public async Task DuplicateIdsAndConfigurationGraphChangesAreRejected()
    {
        using var fixture = new GenerationFixture();
        var entry = fixture.Module("Entry");
        var other = fixture.Module("Other");
        var original = File.ReadAllText(other);
        File.WriteAllText(other, original.Replace("test.Other", "test.Entry"));
        (await fixture.GenerateAsync()).AssertFailure("Duplicate module ID");
        File.WriteAllText(other, original);

        File.WriteAllText(entry, File.ReadAllText(entry).Replace("Role = ModuleRole.Runtime,", """
            Role = ModuleRole.Runtime,
                    PrivateDependencies = context.Configuration == BuildConfiguration.Debug ? ["test.Other"] : [],
            """));
        (await fixture.GenerateAsync()).AssertFailure("must remain stable");
    }

    [Fact]
    public async Task RuleCompilerDiagnosticsAndRemovedBindingsPropertyAreReported()
    {
        using var fixture = new GenerationFixture();
        var rule = fixture.Module("Entry", "this is invalid C#,");
        (await fixture.GenerateAsync()).AssertFailure("compilation failed");
        File.WriteAllText(rule, File.ReadAllText(rule).Replace("this is invalid C#,", "GenerateBindings = true,"));
        (await fixture.GenerateAsync()).AssertFailure("CS0117");
    }

    [Fact]
    public async Task DiscoveryFindsToolsAndSkipsOutputsAndNestedProjects()
    {
        using var fixture = new GenerationFixture();
        fixture.Module("Entry");

        void Write(string relative, string content)
        {
            var path = Path.Combine(fixture.Root, relative);
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            File.WriteAllText(path, content);
        }

        Write("Source/Tools/Extra/Extra.csproj", "<Project />");
        Write("Source/Tools/Extra.Tests/Extra.Tests.csproj", "<Project />");
        foreach (var directory in new[]
        {
            "Artifacts", "Source/bin", "Source/OBJ", "Source/Runtime/Artifacts",
            "Source/.git", "Source/.vs", "Samples",
        })
        {
            Write(directory + "/Invalid.Module.cs", "invalid C#");
        }

        Write("Source/Tools/Extra/obj/Hidden.csproj", "<Project />");
        Write("Source/Tools/Extra/Artifacts/Hidden.csproj", "<Project />");
        Write("Targets/obj/Invalid.Target.json", "invalid JSON");
        Write("Source/Nested/Nested.libeproj", "{}");
        Write("Source/Nested/Invalid.Module.cs", "invalid C#");
        Write("Source/Tools/Nested/Nested.libeproj", "{}");
        Write("Source/Tools/Nested/Hidden.csproj", "<Project />");
        (await fixture.GenerateAsync()).AssertSuccess();

        var solution = File.ReadAllText(fixture.SolutionPath);
        Assert.Contains("Source/Tools/Extra/Extra.csproj", solution);
        Assert.Contains("Source/Tools/Extra.Tests/Extra.Tests.csproj", solution);
        Assert.DoesNotContain("Hidden", solution);
        Assert.Contains("TestEngine.libeproj", OwnerSection(solution, "Engine"));
        Assert.DoesNotContain("TestEngine.libeproj", string.Join(';', DefinitionPaths(fixture.Project("Entry"))));
    }

    [Fact]
    public async Task RuleFileAndTypeConventionDoesNotDetermineModuleId()
    {
        using var fixture = new GenerationFixture();
        var original = fixture.Module("Entry");
        var renamed = Path.Combine(Path.GetDirectoryName(original)!, "DifferentRule.Module.cs");
        File.WriteAllText(renamed, File.ReadAllText(original).Replace("class Entry", "class DifferentRule"));
        File.Delete(original);
        (await fixture.GenerateAsync()).AssertSuccess();
        Assert.True(File.Exists(fixture.ProjectPath("Entry")));
        Assert.Contains(DefinitionPaths(fixture.Project("Entry")), path => path.EndsWith("DifferentRule.Module.cs"));
    }

    [Fact]
    public async Task InvalidRuleTypeDiscoveryIsRejected()
    {
        using var fixture = new GenerationFixture();
        var rule = fixture.Module("Entry");
        var original = File.ReadAllText(rule);
        File.WriteAllText(rule, original.Replace("class Entry", "class Wrong"));
        (await fixture.GenerateAsync()).AssertFailure("type named 'Entry'");

        var otherDirectory = Path.Combine(fixture.Root, "Source", "Runtime", "Other");
        Directory.CreateDirectory(otherDirectory);
        File.WriteAllText(rule, original);
        File.WriteAllText(Path.Combine(otherDirectory, "Entry.Module.cs"), original.Replace("namespace TestRules;", "namespace OtherRules;"));
        (await fixture.GenerateAsync()).AssertFailure("found 2");
    }

    [Fact]
    public async Task GenerationCompilesRulesWithoutDotnetOnPathOrTemporaryProjects()
    {
        using var fixture = new GenerationFixture
        {
            HideDotnetFromPath = true,
        };
        fixture.Module("Entry");
        (await fixture.GenerateAsync()).AssertSuccess();
        Assert.True(File.Exists(fixture.ProjectPath("Entry")));
        Assert.EndsWith("Engine.Assets.csproj", Assert.Single(Directory.GetFiles(fixture.Root, "*.csproj", SearchOption.AllDirectories)));
        Assert.False(Directory.Exists(Path.Combine(fixture.Root, "Artifacts", "Obj", "Rules")));
    }

    private static string OwnerSection(string solution, string owner) =>
        XDocument.Parse(solution).Root!.Elements("Folder")
            .Single(folder => (string?)folder.Attribute("Name") == $"/{owner}/").ToString();

    private static string CompileSetting(XDocument project, string setting) =>
        project.Root!.Element(Ns + "ItemDefinitionGroup")!.Element(Ns + "ClCompile")!.Element(Ns + setting)!.Value;
}
