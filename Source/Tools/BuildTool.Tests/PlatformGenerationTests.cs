using System.Xml.Linq;
using Xunit;
using static BuildTool.Tests.GenerationFixture;

namespace BuildTool.Tests;

public sealed class PlatformGenerationTests
{
    [Theory]
    [InlineData("Executable", "Console")]
    [InlineData("WindowedExecutable", "Windows")]
    public async Task WindowsExecutableLinksTheFullClosureOnceAndOnlyCompilesItsEntryAsApplication(string kind, string subsystem)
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
        Assert.All(entry.Descendants(Ns + "ConfigurationType"), type => Assert.Equal("Application", type.Value));
        Assert.All(fixture.Project("Leaf").Descendants(Ns + "ConfigurationType"), type => Assert.Equal("StaticLibrary", type.Value));
        var links = entry.Descendants(Ns + "Link").ToArray();
        Assert.Equal(2, links.Length);
        foreach (var link in links)
        {
            var libraries = link.Element(Ns + "AdditionalDependencies")!.Value.Split(';');
            Assert.Single(libraries, path => path.EndsWith("test.Leaf.lib"));
            Assert.Single(libraries, path => path.EndsWith("test.Left.lib"));
            Assert.Single(libraries, path => path.EndsWith("test.Right.lib"));
            Assert.Contains("user32.lib", libraries);
            Assert.DoesNotContain("unused.lib", libraries);
            Assert.Equal(subsystem, link.Element(Ns + "SubSystem")!.Value);
        }

        var nativeEntries = File.ReadAllText(fixture.SolutionPath).Split('\n')
            .Where(line => line.StartsWith("Project(\"{8BC9CEB8", StringComparison.Ordinal)).ToArray();
        Assert.Contains("test.Entry.vcxproj", nativeEntries[0]);
        Assert.Contains("= \"Editor\"", File.ReadAllText(fixture.SolutionPath));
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
        Assert.All(contracts.Descendants(Ns + "ConfigurationType"), type => Assert.Equal("Utility", type.Value));
        Assert.Single(Items(contracts, "ClInclude"));
        Assert.DoesNotContain("test.Contracts.lib", fixture.Project("Entry").ToString());
        Assert.Contains("Contracts\\Include", fixture.Project("Entry").ToString());

        (await fixture.GenerateAsync("Test", "--platform", "Linux")).AssertSuccess();
        var cmake = File.ReadAllText(CMakePath(fixture));
        Assert.Contains("add_library(test.Contracts INTERFACE)", cmake);
        Assert.DoesNotContain("set_target_properties(test.Contracts", cmake);
    }

    [Fact]
    public async Task LinuxGenerationIsPortableDeterministicAndPreservesTheWindowsSolution()
    {
        using var fixture = new GenerationFixture();
        fixture.Module("Entry", "PrivateDefinitions = context.Configuration == BuildConfiguration.Debug ? [\"DEBUG_RULE\"] : [\"RELEASE_RULE\"],");
        File.WriteAllText(fixture.SolutionPath, "Windows solution");
        (await fixture.GenerateAsync("Test", "--platform", "Linux")).AssertSuccess();
        var path = CMakePath(fixture);
        var before = (File.ReadAllText(path), File.GetLastWriteTimeUtc(path));
        (await fixture.GenerateAsync("Test", "--platform", "Linux")).AssertSuccess();
        Assert.Equal(before, (File.ReadAllText(path), File.GetLastWriteTimeUtc(path)));
        Assert.Equal("Windows solution", File.ReadAllText(fixture.SolutionPath));
        Assert.DoesNotContain(fixture.Root, before.Item1);
        Assert.Contains("${LIBE_PROJECT_ROOT}/Source/Runtime/Entry/Private/Entry.cpp", before.Item1);
        Assert.Contains("set(CMAKE_CXX_STANDARD 23)", before.Item1);
        Assert.Contains("set(CMAKE_CXX_EXTENSIONS OFF)", before.Item1);
        Assert.Contains("DEBUG_RULE", before.Item1);
        Assert.DoesNotContain("RELEASE_RULE", before.Item1);
        Assert.Contains("RELEASE_RULE", File.ReadAllText(CMakePath(fixture, "Release")));
        Assert.Contains("add_library(test.Entry STATIC)", before.Item1);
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
        var cmake = File.ReadAllText(CMakePath(fixture));
        Assert.Contains("add_executable(test.Entry)", cmake);
        Assert.Contains("find_package(X11 REQUIRED)", cmake);
        Assert.Contains("X11::X11", cmake);
        Assert.Contains("Entry/Linux/Main.cpp", cmake);
        Assert.DoesNotContain("test.Windows", cmake);
        Assert.DoesNotContain("Windows/Main.cpp", cmake);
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

    private static string CMakePath(GenerationFixture fixture, string configuration = "Debug") =>
        Path.Combine(fixture.Root, "Artifacts", "Projects", "Test", "Linux", "x64", configuration, "CMakeLists.txt");
}
