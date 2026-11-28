using System.Xml.Linq;
using Xunit;
using static BuildTool.Tests.GenerationFixture;

namespace BuildTool.Tests;

public sealed class PlatformGenerationTests
{
    [Theory]
    [InlineData("Executable")]
    [InlineData("WindowedExecutable")]
    public async Task WindowsExecutableDelegatesTheSelectedClosureOnceToBuildTool(string kind)
    {
        using var fixture = new GenerationFixture();
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = kind;
        fixture.Module("Leaf", "SystemLibraries = [\"user32.lib\"],");
        fixture.Module("Left", "PrivateDependencies = [\"test.Leaf\"],");
        fixture.Module("Right", "PublicDependencies = [\"test.Leaf\"],");
        fixture.Module("Unused", "SystemLibraries = [\"unused.lib\"],");
        fixture.Module("Entry", "PrivateDependencies = [\"test.Left\", \"test.Right\"],", "Editor");
        (await fixture.GenerateAsync()).AssertSuccess();

        var entry = fixture.Project("Entry");
        Assert.All(entry.Descendants(Ns + "ConfigurationType"), type => Assert.Equal("Makefile", type.Value));
        Assert.All(fixture.Project("Leaf").Descendants(Ns + "ConfigurationType"), type => Assert.Equal("Makefile", type.Value));
        var plan = System.Text.Json.Nodes.JsonNode.Parse(File.ReadAllText(PlanPath(fixture, platform: "Windows")))!;
        Assert.Equal(kind, plan["OutputKind"]!.GetValue<string>());
        var plannedModules = plan["Modules"]!.AsArray();
        Assert.Contains(plannedModules, module => module!["Id"]!.GetValue<string>() == "test.Leaf");
        Assert.DoesNotContain(plannedModules, module => module!["Id"]!.GetValue<string>() == "test.Unused");
        Assert.Contains("user32.lib", plannedModules.Single(module => module!["Id"]!.GetValue<string>() == "test.Leaf")!["SystemLibraries"]!.ToJsonString());
        Assert.All(entry.Descendants(Ns + "NMakeOutput"), output => Assert.EndsWith("test.Entry.exe", output.Value));
        Assert.Empty(entry.Descendants(Ns + "Link"));

        var solution = XDocument.Load(fixture.SolutionPath);
        Assert.Equal("Solution", solution.Root!.Name.LocalName);
        Assert.Equal(new[]
        {
            "Development", "Debug", "DebugGame", "Release"
        }, solution.Root.Element("Configurations")!.Elements("BuildType").Select(element => (string)element.Attribute("Name")!));
        Assert.Equal("x64", (string?)Assert.Single(solution.Root.Element("Configurations")!.Elements("Platform")).Attribute("Name"));
        var nativeEntries = solution.Descendants("Project")
            .Where(element => ((string?)element.Attribute("Path"))?.EndsWith(".vcxproj", StringComparison.Ordinal) == true).ToArray();
        Assert.EndsWith("test.Entry.vcxproj", (string)nativeEntries[0].Attribute("Path")!);
        Assert.Contains(solution.Descendants("Folder"), folder => (string?)folder.Attribute("Name") == "/Engine/Editor/");
        Assert.All(entry.Descendants(Ns + "NMakeBuildCommandLine"), command =>
        {
            Assert.Contains(" build ", command.Value);
            Assert.Contains("--target Test", command.Value);
            Assert.DoesNotContain("--module", command.Value);
        });
        foreach (var module in new[]
        {
            "Entry", "Leaf", "Left", "Right"
        })
        {
            var nativeProject = fixture.Project(module);
            // VS schedules native references independently of the BuildReference metadata.
            Assert.Empty(nativeProject.Descendants(Ns + "ProjectReference"));
            Assert.Equal("false", Assert.Single(nativeProject.Descendants(Ns + "BuildProjectReferences")).Value);
            foreach (var command in nativeProject.Descendants().Where(element => element.Name.LocalName is
                "NMakeBuildCommandLine" or "NMakeReBuildCommandLine" or "NMakeCleanCommandLine"))
            {
                if (module == "Entry")
                {
                    Assert.DoesNotContain("--module", command.Value);
                }
                else
                {
                    Assert.Contains("--module test." + module, command.Value);
                }
            }
        }

        var defaultBuilds = nativeEntries.Where(element => (string?)element.Element("Build")?.Attribute("Project") != "false").ToArray();
        Assert.EndsWith("test.Entry.vcxproj", (string)Assert.Single(defaultBuilds).Attribute("Path")!);
        Assert.All(nativeEntries, element => Assert.Equal("x64", (string?)element.Element("Platform")?.Attribute("Project")));
    }

    [Fact]
    public async Task HeaderOnlyModulesRemainVisibleWithoutInventingALibrary()
    {
        using var fixture = new GenerationFixture();
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = "Executable";
        MakeHeaderOnly(fixture, "Contracts");
        fixture.Module("Entry", "PrivateDependencies = [\"test.Contracts\"],");
        (await fixture.GenerateAsync()).AssertSuccess();
        var contracts = fixture.Project("Contracts");
        Assert.All(contracts.Descendants(Ns + "ConfigurationType"), type => Assert.Equal("Makefile", type.Value));
        Assert.Single(Items(contracts, "ClInclude"));
        Assert.DoesNotContain("test.Contracts.lib", fixture.Project("Entry").ToString());
        Assert.Contains("Contracts\\Public", fixture.Project("Entry").ToString());

        (await fixture.GenerateAsync("Test", "--platform", "Linux")).AssertSuccess();
        var plan = File.ReadAllText(PlanPath(fixture));
        Assert.Contains("test.Contracts", plan);
        Assert.DoesNotContain("test.Contracts.a", plan);
    }

    [Fact]
    public async Task LinuxDescriptionIsPortableDeterministicAndPreservesTheWindowsSolution()
    {
        using var fixture = new GenerationFixture();
        fixture.Module("Entry", "PrivateDefinitions = context.Configuration == BuildConfiguration.Debug ? [\"DEBUG_RULE\"] : [\"RELEASE_RULE\"],");
        File.WriteAllText(fixture.SolutionPath, "Windows solution");
        (await fixture.GenerateAsync("Test", "--platform", "Linux")).AssertSuccess();
        var path = PlanPath(fixture);
        var before = (File.ReadAllText(path), File.GetLastWriteTimeUtc(path));
        (await fixture.GenerateAsync("Test", "--platform", "Linux")).AssertSuccess();
        Assert.Equal(before, (File.ReadAllText(path), File.GetLastWriteTimeUtc(path)));
        Assert.Equal("Windows solution", File.ReadAllText(fixture.SolutionPath));
        Assert.DoesNotContain(fixture.Root, before.Item1);
        Assert.Contains("Source/Runtime/Entry/Private/Entry.cpp", before.Item1);
        Assert.Equal("c++23", System.Text.Json.Nodes.JsonNode.Parse(before.Item1)!["Standard"]!.GetValue<string>());
        Assert.DoesNotContain("gnu++23", before.Item1);
        Assert.Contains("DEBUG_RULE", before.Item1);
        Assert.DoesNotContain("RELEASE_RULE", before.Item1);
        Assert.Contains("RELEASE_RULE", File.ReadAllText(PlanPath(fixture, "Release")));
        Assert.Contains("StaticLibrary", before.Item1);
    }

    [Fact]
    public async Task PlatformContextSelectsTheBackendAndEntrySources()
    {
        using var fixture = new GenerationFixture();
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = "Executable";
        fixture.Module("Windows", "SystemLibraries = [\"user32.lib\"],");
        fixture.Module("Linux", "SystemLibraries = [\"X11\"],");
        fixture.Module("Entry", """
            PrivateDependencies = context.Platform == "Windows" ? ["test.Windows"] : ["test.Linux"],
            SourceDirectories = [context.Platform],
            """);
        foreach (var platform in new[]
        {
            "Windows", "Linux",
        })
        {
            var directory = Path.Combine(fixture.Root, "Source", "Runtime", "Entry", platform);
            Directory.CreateDirectory(directory);
            File.WriteAllText(Path.Combine(directory, "Main.cpp"), """
                int main()
                {
                    return 0;
                }
                """);
        }

        (await fixture.GenerateAsync()).AssertSuccess();
        Assert.True(File.Exists(fixture.ProjectPath("Windows")));
        Assert.False(File.Exists(fixture.ProjectPath("Linux")));
        Assert.Contains("Windows\\Main.cpp", fixture.Project("Entry").ToString());
        Assert.DoesNotContain("Linux\\Main.cpp", fixture.Project("Entry").ToString());
        (await fixture.GenerateAsync("Test", "--platform", "Linux")).AssertSuccess();
        var plan = File.ReadAllText(PlanPath(fixture));
        Assert.Contains("Executable", plan);
        Assert.Contains("X11", plan);
        Assert.Contains("SystemLibraries", plan);
        Assert.Contains("Entry/Linux/Main.cpp", plan);
        Assert.DoesNotContain("test.Windows", plan);
        Assert.DoesNotContain("Windows/Main.cpp", plan);
    }

    [Fact]
    public async Task InvalidHeaderOnlyEntryAndPrivateSettingsAreRejectedBeforeWriting()
    {
        using var fixture = new GenerationFixture();
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = "Executable";
        var rule = MakeHeaderOnly(fixture, "Entry");
        File.WriteAllText(fixture.SolutionPath, "previous");
        (await fixture.GenerateAsync()).AssertFailure("must contain C++ sources");
        Assert.Equal("previous", File.ReadAllText(fixture.SolutionPath));
        File.WriteAllText(rule, File.ReadAllText(rule).Replace("Role = ModuleRole.Runtime,",
            "Role = ModuleRole.Runtime, PrivateDefinitions = [\"PRIVATE\"],"));
        (await fixture.GenerateAsync()).AssertFailure("Header-only module");
    }

    [Fact]
    public async Task SystemLibraryNamesRejectPathsAndBuildExpressions()
    {
        using var fixture = new GenerationFixture();
        fixture.Module("Entry", "SystemLibraries = [\"../outside.lib\"],");
        (await fixture.GenerateAsync()).AssertFailure("invalid system library name");
    }

    private static string MakeHeaderOnly(GenerationFixture fixture, string name)
    {
        var rule = fixture.Module(name);
        File.Delete(Path.Combine(Path.GetDirectoryName(rule)!, "Private", name + ".cpp"));
        return rule;
    }

    private static string PlanPath(GenerationFixture fixture, string configuration = "Debug", string platform = "Linux") =>
        Path.Combine(fixture.Root, "Artifacts", "Projects", "Test", platform, "x64", configuration, "build-plan.json");
}
