using BuildTool.Execution;
using BuildTool.Installations;
using BuildTool.ProjectModel;
using BuildTool.Rules;
using Xunit;

namespace BuildTool.Tests;

public sealed class SlateCoreTests
{
    [Fact]
    public async Task RenderModulesOwnTheirShadersWithoutRenderCoreDependingOnSlate()
    {
        using var fixture = new GenerationFixture();
        fixture.CopyEngineRuntime();
        fixture.Module("Entry", "PrivateDependencies = [\"libe.RenderCore\", \"libe.SlateCore\"],");
        var platform = OperatingSystem.IsWindows() ? "Windows" : "Linux";
        (await fixture.GenerateAsync("Test", "--platform", platform)).AssertSuccess();
        var project = await EvaluatedProject.LoadAsync(Path.Combine(fixture.Root, "libe.project.json"), "Test", platform, "x64");
        foreach (var configuration in project.Configurations)
        {
            var modules = configuration.Modules;
            Assert.Equal(new[]
            {
                "TriangleVertex", "TrianglePixel",
            }, modules["libe.RenderCore"].Definition.Shaders.Select(shader => shader.Name));
            Assert.Equal(new[]
            {
                "SlateColorVertex", "SlateColorPixel",
            }, modules["libe.SlateCore"].Definition.Shaders.Select(shader => shader.Name));
            Assert.DoesNotContain("libe.SlateCore", modules["libe.RenderCore"].Dependencies);
            Assert.Contains("libe.RenderCore", modules["libe.SlateCore"].Dependencies);
        }
    }

    [Theory]
    [InlineData(BuildConfiguration.Debug)]
    [InlineData(BuildConfiguration.Release)]
    public async Task NativeWidgetTreeOwnership(BuildConfiguration configuration)
    {
        using var fixture = new GenerationFixture();
        fixture.CopyEngineRuntime();
        fixture.Module("Entry", "PrivateDependencies = [\"libe.SlateCore\"],");
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = "Executable";
        File.Copy(Path.Combine(fixture.Root, "Source", "Runtime", "SlateCore", "Tests", "WidgetTests.cpp"),
            Path.Combine(fixture.Root, "Source", "Runtime", "Entry", "Private", "Entry.cpp"), overwrite: true);
        var platform = OperatingSystem.IsWindows() ? "Windows" : "Linux";
        (await fixture.GenerateAsync("Test", "--platform", platform)).AssertSuccess();
        var project = await EvaluatedProject.LoadAsync(Path.Combine(fixture.Root, "libe.project.json"), "Test", platform, "x64");
        await NativeBuilder.ExecuteAsync(project, configuration, "build", "default", null, 2, CancellationToken.None);
        var installation = await Installation.DiscoverAsync(platform, "default", CancellationToken.None);
        var binary = Path.Combine(fixture.Root, "Artifacts", "Bin", "Test", platform, "x64", configuration.ToString(), "test.Entry",
            installation.BinaryName("test.Entry", true));
        var diagnostics = await new NativeCommand(binary, [], fixture.Root, new Dictionary<string, string>()).RunAsync(CancellationToken.None);
        Assert.Contains("Widget tree checks passed.", diagnostics);
    }
}
