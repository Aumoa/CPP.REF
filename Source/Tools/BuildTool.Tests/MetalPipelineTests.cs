using BuildTool.Execution;
using BuildTool.ProjectModel;
using BuildTool.Rules;
using Xunit;
using Xunit.Abstractions;

namespace BuildTool.Tests;

public sealed class MetalPipelineTests(ITestOutputHelper output)
{
    [MacOSFact]
    [Trait("Category", "Graphics")]
    public async Task TriangleDrawsAndRetainsResources()
    {
        const BuildConfiguration configuration = BuildConfiguration.Debug;
        using var fixture = new GenerationFixture();
        fixture.CopyEngineRuntime();
        fixture.Module("Entry", """
            PrivateDependencies = ["libe.MetalRhi"],
            Shaders = [new("Private/MetalTriangle.metal", "", "metal-library", "MetalTriangleLibrary")],
            """);
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = "Executable";
        var destination = Path.Combine(fixture.Root, "Source", "Runtime", "Entry", "Private");
        File.Delete(Path.Combine(destination, "Entry.cpp"));
        var tests = Path.Combine(fixture.Root, "Source", "Runtime", "MetalRhi", "Tests");
        File.Copy(Path.Combine(tests, "MetalTriangleSmoke.mm"), Path.Combine(destination, "Main.mm"));
        File.Copy(Path.Combine(tests, "MetalTriangle.metal"), Path.Combine(destination, "MetalTriangle.metal"));
        var project = await EvaluatedProject.LoadAsync(fixture.WriteDefinitions(), "Test", "MacOS", "arm64");
        using var timeout = new CancellationTokenSource(TimeSpan.FromMinutes(3));
        await NativeBuilder.ExecuteAsync(project, configuration, "build", "default", null, 2, timeout.Token);
        var binary = Path.Combine(fixture.Root, "Artifacts", "Bin", "Test", "MacOS", "arm64", configuration.ToString(), "test.Entry", "test.Entry");
        var result = await new NativeCommand(binary, [], fixture.Root, new Dictionary<string, string>
        {
            ["MTL_DEBUG_LAYER"] = "1",
        }).RunAsync(timeout.Token);
        output.WriteLine(result);
        Assert.Contains("METAL_TRIANGLE_PASS", result);
        Assert.DoesNotContain("Validation Error", result, StringComparison.OrdinalIgnoreCase);
        Assert.DoesNotContain("failed assertion", result, StringComparison.OrdinalIgnoreCase);
    }
}
