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
    [InlineData("MacOS", "WindowedExecutable", "Console")]
    [InlineData("Android", "WindowedExecutable", "Android")]
    [InlineData("iOS", "WindowedExecutable", "iOS")]
    [InlineData("iOSSimulator", "WindowedExecutable", "iOS")]
    public async Task RuntimeProductReusesRealLaunchRulesWithoutEditorDependencies(string platform, string outputKind, string entryDirectory)
    {
        using var fixture = new GenerationFixture();
        fixture.CopyEngineRuntime();
        fixture.Module("Entry", "PrivateDependencies = [\"libe.Launch\"],");
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = outputKind;
        var architecture = platform is "Windows" or "Linux" ? "x64" : "arm64";
        (await fixture.GenerateAsync("Test", "--platform", platform, "--architecture", architecture)).AssertSuccess();
        if (platform == "Windows")
        {
            var launch = XDocument.Load(Path.Combine(fixture.Root, "Artifacts", "Projects", "Test",
                "libe.Launch", "libe.Launch.vcxproj"));
            var main = Assert.Single(Items(launch, "ClCompile"), item => ((string)item.Attribute("Include")!).EndsWith("Main.cpp"));
            Assert.Contains($"Entry\\{entryDirectory}\\Main.cpp", (string)main.Attribute("Include")!);
            Assert.All(launch.Descendants(Ns + "ConfigurationType"), type => Assert.Equal("Makefile", type.Value));
            var plan = System.Text.Json.Nodes.JsonNode.Parse(File.ReadAllText(Path.Combine(fixture.Root,
                "Artifacts", "Projects", "Test", "Windows", "x64", "Debug", "build-plan.json")))!;
            var modules = plan["Modules"]!.AsArray();
            Assert.True(modules.Single(module => module!["Id"]!.GetValue<string>() == "libe.Launch")!["LinkWholeArchive"]!.GetValue<bool>());
            Assert.False(modules.Single(module => module!["Id"]!.GetValue<string>() == "libe.Engine")!["LinkWholeArchive"]!.GetValue<bool>());
            Assert.DoesNotContain("Editor", File.ReadAllText(fixture.SolutionPath));
            Assert.DoesNotContain("Engine\\Public", fixture.Project("Entry").Descendants(Ns + "AdditionalIncludeDirectories").First().Value);
        }
        else
        {
            var plan = File.ReadAllText(Path.Combine(fixture.Root, "Artifacts", "Projects", "Test",
                platform, architecture, "Debug", "build-plan.json"));
            Assert.Contains("libe.Launch", plan);
            Assert.Contains("test.Entry", plan);
            var entryFile = entryDirectory == "iOS" ? "Main.mm" : "Main.cpp";
            Assert.Contains($"Launch/Entry/{entryDirectory}/{entryFile}", plan);
            Assert.DoesNotContain("Launch/Entry/Windows/Main.cpp", plan);
            var modules = System.Text.Json.Nodes.JsonNode.Parse(plan)!["Modules"]!.AsArray();
            Assert.True(modules.Single(module => module!["Id"]!.GetValue<string>() == "libe.Launch")!["LinkWholeArchive"]!.GetValue<bool>());
            if (platform is "Android" or "iOS" or "iOSSimulator")
            {
                Assert.Contains(platform == "Android" ? "libe.AndroidPlatform" : "libe.IOSPlatform", plan);
                Assert.Contains(platform == "Android" ? "libe.VulkanRhi" : "libe.MetalRhi", plan);
                Assert.DoesNotContain("Cocoa", plan);
                Assert.DoesNotContain("libe.ManagedHost", plan);
                Assert.DoesNotContain("libe.Engine", plan);

                // The same OS entry point must support a reflected, native-only game.
                fixture.Module("Entry", """
                    PrivateDependencies = ["libe.Launch", "libe.Engine"],
                    GenerateReflection = true,
                    """);
                (await fixture.GenerateAsync("Test", "--platform", platform)).AssertSuccess();
                var game = System.Text.Json.Nodes.JsonNode.Parse(File.ReadAllText(Path.Combine(fixture.Root,
                    "Artifacts", "Projects", "Test", platform, architecture, "Debug", "build-plan.json")))!;
                var gameModules = game["Modules"]!.AsArray();
                var launch = gameModules.Single(module => module!["Id"]!.GetValue<string>() == "libe.Launch")!;
                Assert.Contains("libe.Engine", launch["PrivateDependencies"]!.AsArray().Select(id => id!.GetValue<string>()));
                Assert.Contains(gameModules, module => module!["Id"]!.GetValue<string>() == "libe.RenderCore");
                Assert.DoesNotContain(gameModules, module => module!["Id"]!.GetValue<string>() == "libe.ManagedHost");
                Assert.Empty(game["ManagedProjects"]!.AsArray());
            }
            else
            {
                Assert.False(modules.Single(module => module!["Id"]!.GetValue<string>() == "libe.Engine")!["LinkWholeArchive"]!.GetValue<bool>());
            }
            Assert.DoesNotContain("EditorEngine", plan);
        }
    }

    [Fact]
    public async Task ServerRequiresConsoleOutputAndRejectsEditorDependencies()
    {
        using var fixture = new GenerationFixture();
        fixture.Module("Entry");
        fixture.Module("Workspace", role: "Editor");
        var target = fixture.Targets["Targets/Test.Target.json"];
        target["additionalModules"] = new System.Text.Json.Nodes.JsonArray("test.Workspace");
        target["type"] = "Server";
        target["outputKind"] = "WindowedExecutable";
        (await fixture.GenerateAsync()).AssertFailure("requires outputKind Executable");
        target["outputKind"] = "Executable";
        (await fixture.GenerateAsync()).AssertFailure("cannot include Editor modules");
    }

    [Fact]
    public async Task WholeArchiveLinkingRejectsHeaderOnlyAndExecutableEntryModules()
    {
        using var fixture = new GenerationFixture();
        var rule = fixture.Module("Entry", "LinkWholeArchive = true,");
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = "Executable";
        (await fixture.GenerateAsync("Test", "--platform", "Windows", "--architecture", "x64"))
            .AssertFailure("cannot request whole-archive linking for itself");
        File.Delete(Path.Combine(Path.GetDirectoryName(rule)!, "Private", "Entry.cpp"));
        (await fixture.GenerateAsync("Test", "--platform", "Windows", "--architecture", "x64"))
            .AssertFailure("Header-only module");
    }

    [Fact]
    public async Task StaticLibraryTargetStillWorksWhenUnusedLaunchRulesAreDiscovered()
    {
        using var fixture = new GenerationFixture();
        fixture.CopyEngineRuntime();
        fixture.Targets["Targets/Test.Target.json"]["entryModule"] = "libe.Core";
        (await fixture.GenerateAsync("Test", "--platform", "Windows", "--architecture", "x64")).AssertSuccess();
        var projects = Directory.GetFiles(Path.Combine(fixture.Root, "Artifacts", "Projects"), "*.vcxproj", SearchOption.AllDirectories);
        Assert.Equal(new[]
        {
            "ThirdParty.fmt.vcxproj", "libe.Core.vcxproj",
        }, projects.Select(Path.GetFileName).Order(StringComparer.Ordinal));

        var core = System.Xml.Linq.XDocument.Load(projects.Single(path => Path.GetFileName(path) == "libe.Core.vcxproj"));
        var fmt = System.Xml.Linq.XDocument.Load(projects.Single(path => Path.GetFileName(path) == "ThirdParty.fmt.vcxproj"));
        var property = GenerationFixture.Ns + "NMakeForcedIncludes";
        var coreIncludes = core.Descendants(property).ToArray();
        var fmtIncludes = fmt.Descendants(property).ToArray();
        Assert.Equal(4, coreIncludes.Length);
        Assert.Equal(coreIncludes.Length, fmtIncludes.Length);
        Assert.All(coreIncludes, value => Assert.EndsWith("CoreBuild.h", value.Value));
        Assert.All(fmtIncludes, value => Assert.Empty(value.Value));
    }
}
