using BuildTool.Execution;
using BuildTool.Installations;
using BuildTool.ProjectModel;
using BuildTool.Rules;
using Xunit;
using Xunit.Abstractions;

namespace BuildTool.Tests;

public sealed class MetalPipelineTests(ITestOutputHelper output)
{
    [MacOSTheory(requireGui: true)]
    [InlineData(BuildConfiguration.Debug)]
    [InlineData(BuildConfiguration.Release)]
    [Trait("Category", "Graphics")]
    public async Task TriangleDrawsAndRetainsResources(BuildConfiguration configuration)
    {
        await RunAsync(configuration, false);
    }

    [MacOSTheory(requireGui: true, requirePixels: true)]
    [InlineData(BuildConfiguration.Debug)]
    [InlineData(BuildConfiguration.Release)]
    [Trait("Category", "Graphics")]
    public async Task TriangleDisplaysExpectedPixels(BuildConfiguration configuration)
    {
        await RunAsync(configuration, true);
    }

    private async Task RunAsync(BuildConfiguration configuration, bool capturePixels)
    {
        using var fixture = new GenerationFixture();
        fixture.CopyEngineRuntime();
        fixture.Module("Entry", """
            PrivateDependencies = ["libe.MetalRhi", "libe.MacOSPlatform"],
            Shaders = [new("Private/MetalTriangle.metal", "", "metal-library", "MetalTriangleLibrary")],
            """);
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = "WindowedExecutable";
        var destination = Path.Combine(fixture.Root, "Source", "Runtime", "Entry", "Private");
        File.Delete(Path.Combine(destination, "Entry.cpp"));
        var tests = Path.Combine(fixture.Root, "Source", "Runtime", "MetalRhi", "Tests");
        File.Copy(Path.Combine(tests, "MetalTriangleSmoke.mm"), Path.Combine(destination, "Main.mm"));
        File.Copy(Path.Combine(tests, "MetalTriangle.metal"), Path.Combine(destination, "MetalTriangle.metal"));
        (await fixture.GenerateAsync("Test", "--platform", "MacOS", "--architecture", "arm64")).AssertSuccess();
        var project = await EvaluatedProject.LoadAsync(Path.Combine(fixture.Root, "libe.project.json"), "Test", "MacOS", "arm64");
        using var timeout = new CancellationTokenSource(TimeSpan.FromMinutes(3));
        await NativeBuilder.ExecuteAsync(project, configuration, "build", "default", null, 2, timeout.Token);
        var current = await NativeBuilder.ExecuteAsync(project, configuration, "build", "default", null, 2, timeout.Token);
        Assert.Equal(0, current.Compiled);
        Assert.Equal(0, current.Linked);
        var binary = Path.Combine(fixture.Root, "Artifacts", "Bin", "Test", "MacOS", "arm64", configuration.ToString(), "test.Entry", "test.Entry");
        var captures = Path.Combine(AppContext.BaseDirectory, "MetalTriangleCaptures", configuration.ToString());
        var result = await new NativeCommand(binary, capturePixels ? [captures] : [], fixture.Root, new Dictionary<string, string>
        {
            ["MTL_DEBUG_LAYER"] = "1",
        }).RunAsync(timeout.Token);
        output.WriteLine(result);
        Assert.Contains("METAL_TRIANGLE_PASS", result);
        Assert.DoesNotContain("Validation Error", result, StringComparison.OrdinalIgnoreCase);
        Assert.DoesNotContain("failed assertion", result, StringComparison.OrdinalIgnoreCase);
        if (capturePixels)
        {
            Assert.Equal(3, result.Split("TRIANGLE_PIXELS_PASS:", StringSplitOptions.None).Length - 1);
        }
    }
}
