using BuildTool.Execution;
using BuildTool.Installations;
using BuildTool.ProjectModel;
using BuildTool.Rules;
using Xunit;
using Xunit.Abstractions;

namespace BuildTool.Tests;

public sealed class AppleToolchainTests(ITestOutputHelper output)
{
    [MacOSFact(requireGui: true)]
    [Trait("Category", "Graphics")]
    [Trait("RequiresWindow", "true")]
    public async Task MetalSwapchainClearsResizesAndRestores()
    {
        const BuildConfiguration configuration = BuildConfiguration.Debug;
        var capturePixels = Environment.GetEnvironmentVariable("LIBE_MACOS_PIXEL_TEST") == "1";
        using var fixture = new GenerationFixture();
        fixture.CopyEngineRuntime();
        fixture.Module("Entry", "PrivateDependencies = [\"libe.MetalRhi\", \"libe.MacOSPlatform\"],");
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = "WindowedExecutable";
        var destination = Path.Combine(fixture.Root, "Source", "Runtime", "Entry", "Private");
        File.Delete(Path.Combine(destination, "Entry.cpp"));
        File.Copy(Path.Combine(fixture.Root, "Source", "Runtime", "MetalRhi", "Tests", "MetalSwapchainSmoke.mm"),
            Path.Combine(destination, "Main.mm"));
        var project = await EvaluatedProject.LoadAsync(fixture.WriteDefinitions(), "Test", "MacOS", "arm64");
        using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(90));
        await NativeBuilder.ExecuteAsync(project, configuration, "build", "default", null, 2, timeout.Token);
        var binary = Path.Combine(fixture.Root, "Artifacts", "Bin", "Test", "MacOS", "arm64", configuration.ToString(), "test.Entry", "test.Entry");
        var captures = Path.Combine(AppContext.BaseDirectory, "MetalSwapchainCaptures", configuration.ToString());
        var result = await new NativeCommand(binary, capturePixels ? [captures] : [], fixture.Root, new Dictionary<string, string>
        {
            ["MTL_DEBUG_LAYER"] = "1",
        }).RunAsync(timeout.Token);
        output.WriteLine(result);
        Assert.Contains("METAL_SWAPCHAIN_PASS", result);
        if (capturePixels)
        {
            Assert.Equal(3, result.Split("PIXELS_PASS:", StringSplitOptions.None).Length - 1);
        }
        Assert.DoesNotContain("Validation Error", result, StringComparison.OrdinalIgnoreCase);
        Assert.DoesNotContain("failed assertion", result, StringComparison.OrdinalIgnoreCase);
    }

    [MacOSFact(requireGui: true)]
    [Trait("RequiresWindow", "true")]
    public async Task MacOSPlatformOpensWindowAndProcessesEvents()
    {
        using var fixture = new GenerationFixture();
        fixture.CopyEngineRuntime();
        fixture.Module("Entry", "PrivateDependencies = [\"libe.MacOSPlatform\"],");
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = "WindowedExecutable";
        var destination = Path.Combine(fixture.Root, "Source", "Runtime", "Entry", "Private");
        File.Delete(Path.Combine(destination, "Entry.cpp"));
        File.Copy(Path.Combine(fixture.Root, "Source", "Runtime", "MacOSPlatform", "Tests", "MacOSPlatformSmoke.mm"),
            Path.Combine(destination, "Main.mm"));
        var project = await EvaluatedProject.LoadAsync(fixture.WriteDefinitions(), "Test", "MacOS", "arm64");
        using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(45));
        await NativeBuilder.ExecuteAsync(project, BuildConfiguration.Debug, "build", "default", null, 2, timeout.Token);
        var binary = Path.Combine(fixture.Root, "Artifacts", "Bin", "Test", "MacOS", "arm64", "Debug", "test.Entry", "test.Entry");
        var result = await new NativeCommand(binary, [], fixture.Root, new Dictionary<string, string>()).RunAsync(timeout.Token);
        Assert.Contains("PLATFORM_SMOKE_PASS", result);
    }

    [Theory]
    [InlineData(true)]
    [InlineData(false)]
    public async Task NonAppleTargetsRejectAppleInputs(bool useFramework)
    {
        using var fixture = new GenerationFixture();
        fixture.Module("Entry", useFramework ? "Frameworks = [\"Foundation\"]," : "");
        if (!useFramework)
        {
            File.WriteAllText(Path.Combine(fixture.Root, "Source", "Runtime", "Entry", "Private", "Apple.mm"), "int value;\n");
        }
        (await fixture.GenerateAsync("Test", "--platform", "Windows", "--architecture", "x64")).AssertSuccess();
        var project = await EvaluatedProject.LoadAsync(fixture.ManifestPath, "Test", "Windows", "x64");
        if (OperatingSystem.IsWindows())
        {
            var exception = await Assert.ThrowsAsync<NotSupportedException>(() =>
                NativeBuilder.ExecuteAsync(project, BuildConfiguration.Debug, "build", "default", null, 2, CancellationToken.None));
            Assert.Contains("Objective-C++", exception.Message);
        }
    }

    [MacOSTheory]
    [InlineData(BuildConfiguration.Debug, TargetOutputKind.Executable, "MacOS")]
    [InlineData(BuildConfiguration.Release, TargetOutputKind.Executable, "MacOS")]
    [InlineData(BuildConfiguration.Debug, TargetOutputKind.WindowedExecutable, "MacOS")]
    [InlineData(BuildConfiguration.Debug, TargetOutputKind.Executable, "iOS")]
    [InlineData(BuildConfiguration.Debug, TargetOutputKind.Executable, "iOSSimulator")]
    public async Task ObjectiveCppCompilesLinksFoundationAndRebuildsIncrementally(
        BuildConfiguration configuration, TargetOutputKind outputKind, string platform)
    {
        using var fixture = new GenerationFixture();
        fixture.Module("Entry", "Frameworks = [\"Foundation\"],");
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = outputKind.ToString();
        var directory = Path.Combine(fixture.Root, "Source", "Runtime", "Entry", "Private");
        File.Delete(Path.Combine(directory, "Entry.cpp"));
        var source = Path.Combine(directory, "Entry.mm");
        File.WriteAllText(source, """
            #import <Foundation/Foundation.h>
            #include <string>
            int main()
            {
                @autoreleasepool
                {
                    NSString* text = @"libe";
                    return std::string([text UTF8String]) == "libe" ? 0 : 1;
                }
            }
            """);
        (await fixture.GenerateAsync("Test", "--platform", platform, "--architecture", "arm64")).AssertSuccess();
        var project = await EvaluatedProject.LoadAsync(fixture.ManifestPath, "Test", platform, "arm64");
        var first = await NativeBuilder.ExecuteAsync(project, configuration, "build", "default", null, 2, CancellationToken.None);
        Assert.Equal(1, first.Compiled);
        Assert.Equal(1, first.Linked);
        var second = await NativeBuilder.ExecuteAsync(project, configuration, "build", "default", null, 2, CancellationToken.None);
        Assert.Equal(0, second.Compiled);
        Assert.Equal(0, second.Linked);
        var binary = Path.Combine(fixture.Root, "Artifacts", "Bin", "Test", platform, "arm64", configuration.ToString(), "test.Entry", "test.Entry");
        if (platform == "MacOS")
        {
            await new NativeCommand(binary, [], fixture.Root, new Dictionary<string, string>()).RunAsync(CancellationToken.None);
        }
        else
        {
            // Both binaries are arm64. Verify the destination recorded by the linker.
            var metadata = await new NativeCommand("/usr/bin/xcrun", ["vtool", "-show-build", binary],
                fixture.Root, new Dictionary<string, string>()).RunAsync(CancellationToken.None);
            Assert.Matches($@"\bplatform\s+{platform.ToUpperInvariant()}\b", metadata);
        }
    }

    [MacOSFact]
    public async Task AppleLinkerIncludesWholeArchiveWithoutReferencedSymbols()
    {
        using var fixture = new GenerationFixture();
        fixture.Module("Entry", "PrivateDependencies = [\"test.Registration\"],");
        fixture.Module("Registration", "LinkWholeArchive = true,");
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = "Executable";
        File.WriteAllText(Path.Combine(fixture.Root, "Source", "Runtime", "Registration", "Private", "Registration.cpp"), """
            #include <cstdlib>
            namespace
            {
                struct Registration
                {
                    Registration()
                    {
                        setenv("LIBE_FORCE_LOAD_TEST", "registered", 1);
                    }
                };
                Registration instance;
            }
            """);
        File.WriteAllText(Path.Combine(fixture.Root, "Source", "Runtime", "Entry", "Private", "Entry.cpp"), """
            #include <cstdlib>
            #include <cstring>
            int main()
            {
                const char* value = std::getenv("LIBE_FORCE_LOAD_TEST");
                return value != nullptr && std::strcmp(value, "registered") == 0 ? 0 : 1;
            }
            """);
        (await fixture.GenerateAsync("Test", "--platform", "MacOS", "--architecture", "arm64")).AssertSuccess();
        var project = await EvaluatedProject.LoadAsync(fixture.ManifestPath, "Test", "MacOS", "arm64");
        await NativeBuilder.ExecuteAsync(project, BuildConfiguration.Debug, "build", "default", null, 2, CancellationToken.None);
        var binary = Path.Combine(fixture.Root, "Artifacts", "Bin", "Test", "MacOS", "arm64", "Debug", "test.Entry", "test.Entry");
        await new NativeCommand(binary, [], fixture.Root, new Dictionary<string, string>()).RunAsync(CancellationToken.None);
    }
}
