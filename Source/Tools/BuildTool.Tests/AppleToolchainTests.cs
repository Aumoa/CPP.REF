using BuildTool.Execution;
using BuildTool.Installations;
using BuildTool.ProjectModel;
using BuildTool.Rules;
using Xunit;

namespace BuildTool.Tests;

public sealed class AppleToolchainTests
{
    [Fact]
    public async Task MacOSPlatformOpensWindowAndProcessesEvents()
    {
        if (!OperatingSystem.IsMacOS() || Environment.GetEnvironmentVariable("LIBE_MACOS_GUI_TEST") != "1")
        {
            return;
        }

        using var fixture = new GenerationFixture();
        fixture.CopyEngineRuntime();
        fixture.Module("Entry", "PrivateDependencies = [\"libe.MacOSPlatform\"],");
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = "WindowedExecutable";
        var destination = Path.Combine(fixture.Root, "Source", "Runtime", "Entry", "Private");
        File.Delete(Path.Combine(destination, "Entry.cpp"));
        File.Copy(Path.Combine(fixture.Root, "Source", "Runtime", "MacOSPlatform", "Tests", "MacOSPlatformSmoke.mm"),
            Path.Combine(destination, "Main.mm"));
        (await fixture.GenerateAsync("Test", "--platform", "MacOS", "--architecture", "arm64")).AssertSuccess();
        var project = await EvaluatedProject.LoadAsync(Path.Combine(fixture.Root, "libe.project.json"), "Test", "MacOS", "arm64");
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
        var project = await EvaluatedProject.LoadAsync(Path.Combine(fixture.Root, "libe.project.json"), "Test", "Windows", "x64");
        if (OperatingSystem.IsWindows())
        {
            var exception = await Assert.ThrowsAsync<NotSupportedException>(() =>
                NativeBuilder.ExecuteAsync(project, BuildConfiguration.Debug, "build", "default", null, 2, CancellationToken.None));
            Assert.Contains("Objective-C++", exception.Message);
        }
    }

    [Theory]
    [InlineData(BuildConfiguration.Debug, TargetOutputKind.Executable)]
    [InlineData(BuildConfiguration.Release, TargetOutputKind.Executable)]
    [InlineData(BuildConfiguration.Debug, TargetOutputKind.WindowedExecutable)]
    public async Task ObjectiveCppCompilesLinksFoundationAndRebuildsIncrementally(
        BuildConfiguration configuration, TargetOutputKind outputKind)
    {
        if (!OperatingSystem.IsMacOS())
        {
            return;
        }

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
        (await fixture.GenerateAsync("Test", "--platform", "MacOS", "--architecture", "arm64")).AssertSuccess();
        var project = await EvaluatedProject.LoadAsync(Path.Combine(fixture.Root, "libe.project.json"), "Test", "MacOS", "arm64");
        var first = await NativeBuilder.ExecuteAsync(project, configuration, "build", "default", null, 2, CancellationToken.None);
        Assert.Equal(1, first.Compiled);
        Assert.Equal(1, first.Linked);
        var second = await NativeBuilder.ExecuteAsync(project, configuration, "build", "default", null, 2, CancellationToken.None);
        Assert.Equal(0, second.Compiled);
        Assert.Equal(0, second.Linked);
        var binary = Path.Combine(fixture.Root, "Artifacts", "Bin", "Test", "MacOS", "arm64", configuration.ToString(), "test.Entry", "test.Entry");
        await new NativeCommand(binary, [], fixture.Root, new Dictionary<string, string>()).RunAsync(CancellationToken.None);
    }
}
