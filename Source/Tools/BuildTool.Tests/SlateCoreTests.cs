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
        fixture.Module("Entry", "PrivateDependencies = [\"libe.RenderCore\", \"libe.SlateRhiRenderer\", \"libe.SlateNullRenderer\", \"libe.Slate\"],");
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
                "SlateGlyphVertex", "SlateGlyphPixel", "SlateImageVertex", "SlateImagePixel", "SlateColorVertex", "SlateColorPixel",
            }, modules["libe.SlateRhiRenderer"].Definition.Shaders.Select(shader => shader.Name));
            Assert.DoesNotContain("libe.SlateCore", modules["libe.RenderCore"].Dependencies);
            Assert.Contains("libe.RenderCore", modules["libe.SlateCore"].Dependencies);
            Assert.Empty(modules["libe.SlateCore"].Definition.Shaders);
            Assert.Contains("libe.SlateCore", modules["libe.SlateRhiRenderer"].Dependencies);
            Assert.Contains("libe.SlateCore", modules["libe.SlateNullRenderer"].Dependencies);
            Assert.Contains("libe.SlateCore", modules["libe.Slate"].Dependencies);
        }
    }

    [Theory]
    [InlineData(BuildConfiguration.Debug)]
    [InlineData(BuildConfiguration.Release)]
    public async Task NativeTextBlockLayout(BuildConfiguration configuration)
    {
        using var fixture = new GenerationFixture();
        fixture.CopyEngineRuntime();
        fixture.Module("Entry", "PrivateDependencies = [\"libe.Slate\", \"libe.SlateNullRenderer\", \"ThirdParty.Abel\"],");
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = "Executable";
        File.Copy(Path.Combine(fixture.Root, "Source", "Runtime", "Slate", "Tests", "TextBlockTests.cpp"),
            Path.Combine(fixture.Root, "Source", "Runtime", "Entry", "Private", "Entry.cpp"), overwrite: true);
        var platform = OperatingSystem.IsWindows() ? "Windows" : OperatingSystem.IsMacOS() ? "MacOS" : "Linux";
        var architecture = OperatingSystem.IsMacOS() ? "arm64" : "x64";
        (await fixture.GenerateAsync("Test", "--platform", platform, "--architecture", architecture)).AssertSuccess();
        var project = await EvaluatedProject.LoadAsync(Path.Combine(fixture.Root, "libe.project.json"), "Test", platform, architecture);
        await NativeBuilder.ExecuteAsync(project, configuration, "build", "default", null, 2, CancellationToken.None);
        var installation = await Installation.DiscoverAsync(platform, "default", CancellationToken.None);
        var binary = Path.Combine(fixture.Root, "Artifacts", "Bin", "Test", platform, architecture, configuration.ToString(), "test.Entry",
            installation.BinaryName("test.Entry", true));
        var diagnostics = await new NativeCommand(binary, [], fixture.Root, new Dictionary<string, string>()).RunAsync(CancellationToken.None);
        Assert.Contains("TextBlock checks passed.", diagnostics);
    }

    [Theory]
    [InlineData(BuildConfiguration.Debug)]
    [InlineData(BuildConfiguration.Release)]
    public async Task NativeWidgetTreeOwnership(BuildConfiguration configuration)
    {
        using var fixture = new GenerationFixture();
        fixture.CopyEngineRuntime();
        fixture.Module("Entry", "PrivateDependencies = [\"libe.Slate\"],");
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = "Executable";
        File.Copy(Path.Combine(fixture.Root, "Source", "Runtime", "Slate", "Tests", "WidgetTests.cpp"),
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
    [Fact]
    public async Task NullRendererPreparesDrawsWithoutAGpu()
    {
        using var fixture = new GenerationFixture();
        fixture.CopyEngineRuntime();
        fixture.Module("Entry", "PrivateDependencies = [\"libe.SlateNullRenderer\"],");
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = "Executable";
        File.Copy(Path.Combine(fixture.Root, "Source", "Runtime", "SlateNullRenderer", "Tests", "SlateNullRendererTests.cpp"),
            Path.Combine(fixture.Root, "Source", "Runtime", "Entry", "Private", "Entry.cpp"), overwrite: true);
        var platform = OperatingSystem.IsWindows() ? "Windows" : "Linux";
        (await fixture.GenerateAsync("Test", "--platform", platform)).AssertSuccess();
        var project = await EvaluatedProject.LoadAsync(Path.Combine(fixture.Root, "libe.project.json"), "Test", platform, "x64");
        await NativeBuilder.ExecuteAsync(project, BuildConfiguration.Debug, "build", "default", null, 2, CancellationToken.None);
        var installation = await Installation.DiscoverAsync(platform, "default", CancellationToken.None);
        var binary = Path.Combine(fixture.Root, "Artifacts", "Bin", "Test", platform, "x64", "Debug", "test.Entry",
            installation.BinaryName("test.Entry", true));
        var diagnostics = await new NativeCommand(binary, [], fixture.Root, new Dictionary<string, string>()).RunAsync(CancellationToken.None);
        Assert.Contains("Slate null renderer checks passed.", diagnostics);
    }

    [Theory]
    [InlineData(BuildConfiguration.Debug)]
    [InlineData(BuildConfiguration.Release)]
    public async Task NativeGlyphCurveNormalization(BuildConfiguration configuration)
    {
        using var fixture = new GenerationFixture();
        fixture.CopyEngineRuntime();
        // The packing helper is CPU-only; this probe requires neither a device nor shader compilation.
        fixture.Module("Entry", "PrivateDependencies = [\"libe.Font\"],");
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = "Executable";
        var renderer = Path.Combine(fixture.Root, "Source", "Runtime", "SlateRhiRenderer");
        var entry = Path.Combine(fixture.Root, "Source", "Runtime", "Entry", "Private");
        File.Copy(Path.Combine(renderer, "Private", "GlyphCurveData.h"), Path.Combine(entry, "GlyphCurveData.h"));
        File.Copy(Path.Combine(renderer, "Tests", "GlyphCurveDataTests.cpp"), Path.Combine(entry, "Entry.cpp"), overwrite: true);
        var platform = OperatingSystem.IsWindows() ? "Windows" : OperatingSystem.IsMacOS() ? "MacOS" : "Linux";
        var architecture = OperatingSystem.IsMacOS() ? "arm64" : "x64";
        (await fixture.GenerateAsync("Test", "--platform", platform, "--architecture", architecture)).AssertSuccess();
        var project = await EvaluatedProject.LoadAsync(Path.Combine(fixture.Root, "libe.project.json"), "Test", platform, architecture);
        await NativeBuilder.ExecuteAsync(project, configuration, "build", "default", null, 2, CancellationToken.None);
        var installation = await Installation.DiscoverAsync(platform, "default", CancellationToken.None);
        var binary = Path.Combine(fixture.Root, "Artifacts", "Bin", "Test", platform, architecture, configuration.ToString(), "test.Entry",
            installation.BinaryName("test.Entry", true));
        var diagnostics = await new NativeCommand(binary, [], fixture.Root, new Dictionary<string, string>()).RunAsync(CancellationToken.None);
        Assert.Contains("Glyph curve checks passed.", diagnostics);
    }

}
