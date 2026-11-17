using BuildTool.Execution;
using BuildTool.Installations;
using BuildTool.ProjectModel;
using BuildTool.Rules;
using Xunit;

namespace BuildTool.Tests;

public sealed class PipelineTests
{
    [Fact]
    [Trait("Category", "Graphics")]
    public async Task PipelinesSurviveRecordedCommandsAndRejectOtherDevices()
    {
        using var fixture = new GenerationFixture();
        fixture.CopyEngineRuntime();
        var platform = OperatingSystem.IsWindows() ? "Windows" : "Linux";
        var backend = OperatingSystem.IsWindows() ? "libe.D3d12Rhi" : "libe.VulkanRhi";
        var platformBackend = OperatingSystem.IsWindows() ? "libe.WindowsPlatform" : "libe.LinuxPlatform";
        fixture.Module("Entry", $$"""
            PrivateDependencies = ["libe.Rhi", "{{backend}}", "{{platformBackend}}"],
            Shaders =
            [
                new("../../../Assets/Shaders/SlateColor.hlsl", "VertexMain", "vs_6_0", "TestVertex"),
                new("../../../Assets/Shaders/SlateColor.hlsl", "PixelMain", "ps_6_0", "TestPixel"),
            ],
            """);
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = "Executable";
        File.Copy(Path.Combine(fixture.Root, "Source", "Runtime", "Rhi", "Tests", "PipelineTests.cpp"),
            Path.Combine(fixture.Root, "Source", "Runtime", "Entry", "Private", "Entry.cpp"), overwrite: true);
        (await fixture.GenerateAsync("Test", "--platform", platform)).AssertSuccess();
        var project = await EvaluatedProject.LoadAsync(Path.Combine(fixture.Root, "libe.project.json"), "Test", platform, "x64");
        await NativeBuilder.ExecuteAsync(project, BuildConfiguration.Debug, "build", "default", null, 2, CancellationToken.None);
        var installation = await Installation.DiscoverAsync(platform, "default", CancellationToken.None);
        var binary = Path.Combine(fixture.Root, "Artifacts", "Bin", "Test", platform, "x64", "Debug", "test.Entry",
            installation.BinaryName("test.Entry", true));
        var environment = new Dictionary<string, string>();
        foreach (var name in new[] { "DISPLAY", "XAUTHORITY" })
        {
            if (Environment.GetEnvironmentVariable(name) is { } value)
            {
                environment[name] = value;
            }
        }
        var diagnostics = await new NativeCommand(binary, [], fixture.Root, environment).RunAsync(CancellationToken.None);
        Assert.Contains("Pipeline lifetime checks passed.", diagnostics);
    }
}
