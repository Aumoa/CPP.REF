using BuildTool.Execution;
using BuildTool.Installations;
using BuildTool.ProjectModel;
using BuildTool.Rules;
using Xunit;

namespace BuildTool.Tests;

public sealed class ComponentTests
{
    [Theory]
    [InlineData(BuildConfiguration.Debug)]
    [InlineData(BuildConfiguration.Release)]
    public async Task NativeActorOwnsComponentsAndBuildsCameraViews(BuildConfiguration configuration)
    {
        using var fixture = new GenerationFixture();
        fixture.CopyEngineRuntime();
        fixture.Module("Entry", "PrivateDependencies = [\"libe.Engine\"],");
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = "Executable";
        File.Copy(Path.Combine(fixture.Root, "Source", "Runtime", "Engine", "Tests", "ComponentTests.cpp"),
            Path.Combine(fixture.Root, "Source", "Runtime", "Entry", "Private", "Entry.cpp"), overwrite: true);
        var platform = OperatingSystem.IsWindows() ? "Windows" : "Linux";
        (await fixture.GenerateAsync("Test", "--platform", platform)).AssertSuccess();
        var project = await EvaluatedProject.LoadAsync(Path.Combine(fixture.Root, "libe.project.json"), "Test", platform, "x64");
        await NativeBuilder.ExecuteAsync(project, configuration, "build", "default", null, 2, CancellationToken.None);
        var installation = await Installation.DiscoverAsync(platform, "default", CancellationToken.None);
        var binary = Path.Combine(fixture.Root, "Artifacts", "Bin", "Test", platform, "x64", configuration.ToString(), "test.Entry",
            installation.BinaryName("test.Entry", true));
        var diagnostics = await new NativeCommand(binary, [], fixture.Root, new Dictionary<string, string>()).RunAsync(CancellationToken.None);
        Assert.Contains("Component and CameraComponent checks passed.", diagnostics);
    }
}
