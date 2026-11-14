using System.Xml.Linq;
using Xunit;
using static BuildTool.Tests.GenerationFixture;

namespace BuildTool.Tests;

public sealed class LaunchGenerationTests
{
    [Theory]
    [InlineData("Windows", "WindowedExecutable", "Windows")]
    [InlineData("Windows", "Executable", "Console")]
    [InlineData("Linux", "WindowedExecutable", "Console")]
    [InlineData("Linux", "Executable", "Console")]
    public async Task RuntimeProductReusesRealLaunchRulesWithoutEditorDependencies(string platform, string outputKind, string entryDirectory)
    {
        using var fixture = new GenerationFixture();
        fixture.CopyEngineRuntime();
        fixture.Module("Entry", "PrivateDependencies = [\"libe.Launch\"],");
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = outputKind;
        (await fixture.GenerateAsync("Test", "--platform", platform)).AssertSuccess();
        if (platform == "Windows")
        {
            var launch = XDocument.Load(Path.Combine(fixture.Root, "Artifacts", "Projects", "Test",
                "libe.Launch", "libe.Launch.vcxproj"));
            var main = Assert.Single(Items(launch, "ClCompile"), item => ((string)item.Attribute("Include")!).EndsWith("Main.cpp"));
            Assert.Contains($"Entry\\{entryDirectory}\\Main.cpp", (string)main.Attribute("Include")!);
            Assert.All(launch.Descendants(Ns + "ConfigurationType"), type => Assert.Equal("StaticLibrary", type.Value));
            var options = fixture.Project("Entry").Descendants(Ns + "Link").First().Element(Ns + "AdditionalOptions")!.Value;
            Assert.Contains("/WHOLEARCHIVE:", options);
            Assert.Contains("libe.Launch.lib\"", options);
            Assert.Equal(1, options.Split("/WHOLEARCHIVE:", StringSplitOptions.None).Length - 1);
            Assert.DoesNotContain("Editor", File.ReadAllText(fixture.SolutionPath));
            Assert.DoesNotContain("Engine\\Include", fixture.Project("Entry").Descendants(Ns + "AdditionalIncludeDirectories").First().Value);
        }
        else
        {
            var cmake = File.ReadAllText(Path.Combine(fixture.Root, "Artifacts", "Projects", "Test",
                "Linux", "x64", "Debug", "CMakeLists.txt"));
            Assert.Contains("add_library(libe.Launch STATIC)", cmake);
            Assert.Contains("add_executable(test.Entry)", cmake);
            Assert.Contains("Launch/Entry/Console/Main.cpp", cmake);
            Assert.DoesNotContain("Launch/Entry/Windows/Main.cpp", cmake);
            Assert.Contains("\"$<LINK_LIBRARY:WHOLE_ARCHIVE,libe.Launch>\"", cmake);
            Assert.DoesNotContain("WHOLE_ARCHIVE,libe.Engine", cmake);
            Assert.DoesNotContain("EditorEngine", cmake);
        }
    }

    [Fact]
    public async Task WholeArchiveLinkingRejectsHeaderOnlyAndExecutableEntryModules()
    {
        using var fixture = new GenerationFixture();
        var rule = fixture.Module("Entry", "LinkWholeArchive = true,");
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = "Executable";
        (await fixture.GenerateAsync()).AssertFailure("cannot request whole-archive linking for itself");
        File.Delete(Path.Combine(Path.GetDirectoryName(rule)!, "Private", "Entry.cpp"));
        (await fixture.GenerateAsync()).AssertFailure("Header-only module");
    }

    [Fact]
    public async Task StaticLibraryTargetStillWorksWhenUnusedLaunchRulesAreDiscovered()
    {
        using var fixture = new GenerationFixture();
        fixture.CopyEngineRuntime();
        fixture.Targets["Targets/Test.Target.json"]["entryModule"] = "libe.Core";
        (await fixture.GenerateAsync()).AssertSuccess();
        var projects = Directory.GetFiles(Path.Combine(fixture.Root, "Artifacts", "Projects"), "*.vcxproj", SearchOption.AllDirectories);
        Assert.EndsWith("libe.Core.vcxproj", Assert.Single(projects));
    }
}
