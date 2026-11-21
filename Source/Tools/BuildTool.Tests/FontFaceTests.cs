using BuildTool.Execution;
using BuildTool.Installations;
using BuildTool.ProjectModel;
using BuildTool.Rules;
using Xunit;

namespace BuildTool.Tests;

public sealed class FontFaceTests
{
    [Fact]
    public async Task CachesOutlinesAndRasterizesReferenceGlyphsWithoutGraphics()
    {
        using var fixture = new GenerationFixture();
        fixture.CopyEngineRuntime();
        var platform = OperatingSystem.IsWindows() ? "Windows" : OperatingSystem.IsMacOS() ? "MacOS" : "Linux";
        var architecture = OperatingSystem.IsMacOS() ? "arm64" : "x64";
        fixture.Module("Entry", """
            PrivateDependencies = ["libe.Font", "ThirdParty.Abel", "ThirdParty.FreeType"],
            """);
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = "Executable";
        File.Copy(Path.Combine(fixture.Root, "Source", "Runtime", "Font", "Private", "GlyphOutlineBuilder.h"),
            Path.Combine(fixture.Root, "Source", "Runtime", "Entry", "Private", "GlyphOutlineBuilder.h"));
        File.Copy(Path.Combine(fixture.Root, "Source", "Runtime", "Font", "Tests", "FontFaceTests.cpp"),
            Path.Combine(fixture.Root, "Source", "Runtime", "Entry", "Private", "Entry.cpp"), overwrite: true);
        (await fixture.GenerateAsync("Test", "--platform", platform, "--architecture", architecture)).AssertSuccess();
        var project = await EvaluatedProject.LoadAsync(Path.Combine(fixture.Root, "libe.project.json"), "Test", platform, architecture);
        await NativeBuilder.ExecuteAsync(project, BuildConfiguration.Debug, "build", "default", null, 2, CancellationToken.None);
        var installation = await Installation.DiscoverAsync(platform, "default", CancellationToken.None);
        var binary = Path.Combine(fixture.Root, "Artifacts", "Bin", "Test", platform, architecture, "Debug", "test.Entry",
            installation.BinaryName("test.Entry", true));
        var diagnostics = await new NativeCommand(binary, [], fixture.Root, new Dictionary<string, string>())
            .RunAsync(CancellationToken.None);
        Assert.Contains("Font face checks passed.", diagnostics);
    }
}
