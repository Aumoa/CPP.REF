using BuildTool.Execution;
using BuildTool.ProjectModel;
using BuildTool.Rules;
using Xunit;
using Xunit.Abstractions;

namespace BuildTool.Tests;

public sealed class WindowsOffscreenEditorTests(ITestOutputHelper output)
{
    private const int Width = 1281;
    private const int Height = 720;

    [WindowsFact]
    [Trait("Category", "Graphics")]
    public async Task OutlinerDeleteRemovesBoxFromSceneAndRenderedFrame()
    {
        // Generated binding response-file paths are deeper than those of the small build fixtures.
        using var fixture = new GenerationFixture(shortPath: true);
        fixture.CopyEngineRuntime();
        var editor = fixture.CopyEngineEditor("EditorEngine");

        var target = fixture.Targets["Targets/Test.Target.json"];
        target["outputKind"] = "Executable";
        target["entryModule"] = "libe.EditorEngine";
        target["scriptEntryPoint"] = "libe.EditorStartup";

        // Supply a console driver in place of Launch's platform entry point.
        var launchRule = Path.Combine(fixture.Root, "Source", "Runtime", "Launch", "Launch.Module.cs");
        var rule = await File.ReadAllTextAsync(launchRule);
        var begin = rule.IndexOf("        SourceDirectories =", StringComparison.Ordinal);
        var end = rule.IndexOf("        PrivateDefinitions =", StringComparison.Ordinal);
        Assert.True(begin >= 0 && end > begin);
        await File.WriteAllTextAsync(launchRule, rule[..begin] + "        SourceDirectories = [\"Private\"],\n" + rule[end..]);
        File.Copy(Path.Combine(editor, "Tests", "WindowsOffscreenEditor.cpp"), Path.Combine(editor, "Private", "Main.cpp"));

        var manifest = fixture.WriteDefinitions();
        var project = await EvaluatedProject.LoadAsync(manifest, "Test", "Windows", "x64");
        using var timeout = new CancellationTokenSource(TimeSpan.FromMinutes(4));
        await NativeBuilder.ExecuteAsync(project, BuildConfiguration.Debug, "build", "default", null, 4, timeout.Token);
        var binary = Path.Combine(fixture.Root, "Artifacts", "Bin", "Test", "Windows", "x64", "Debug",
            "libe.EditorEngine", "libe.EditorEngine.exe");

        var runDirectory = Path.Combine(fixture.Root, "Artifacts", "OffscreenEditor");
        Directory.CreateDirectory(runDirectory);
        await File.WriteAllTextAsync(Path.Combine(runDirectory, "Game.libeproj"), """
            { "schemaVersion": 3, "name": "Offscreen", "owner": "Game" }
            """, timeout.Token);
        var result = await new NativeCommand(binary, [], runDirectory, new Dictionary<string, string>()).RunAsync(timeout.Token);
        output.WriteLine(result);
        Assert.DoesNotContain("Validation Error", result, StringComparison.OrdinalIgnoreCase);

        var before = await ReadCapture(runDirectory, "before", timeout.Token);
        Assert.True(before.HasCameraWorkspace(hasCameraActor: true, sceneView: false), "The Game View camera did not draw.");
        Assert.True(before.HasOutlinerActorAt(1), "The Box was missing from the Outliner.");
        Assert.True(before.HasStaticMeshBox(), "The Box was missing from the Game View.");

        var menu = await ReadCapture(runDirectory, "menu", timeout.Token);
        Assert.True(menu.HasOutlinerMenuAt(24, 70), "Right-clicking the Box did not open the Outliner menu.");

        var after = await ReadCapture(runDirectory, "after", timeout.Token);
        Assert.True(after.HasCameraWorkspace(hasCameraActor: true, sceneView: false),
            "Deleting the Box interfered with the Game View camera.");
        Assert.False(after.HasOutlinerActorAt(1), "The deleted Box was still in the Outliner.");
        Assert.False(after.HasStaticMeshBox(), "The deleted Box was still rendered in the Game View.");
    }

    private static async Task<EditorSmokeTest.WindowCapture> ReadCapture(string directory, string name,
        CancellationToken cancellationToken)
    {
        var rgba = await File.ReadAllBytesAsync(Path.Combine(directory, name + ".rgba"), cancellationToken);
        Assert.Equal(Width * Height * 4, rgba.Length);
        var rgb = new byte[Width * Height * 3];
        for (var pixel = 0; pixel < Width * Height; ++pixel)
        {
            rgba.AsSpan(pixel * 4, 3).CopyTo(rgb.AsSpan(pixel * 3, 3));
        }

        return new EditorSmokeTest.WindowCapture(Width, Height, rgb);
    }

    private sealed class WindowsFactAttribute : FactAttribute
    {
        public WindowsFactAttribute()
        {
            if (!OperatingSystem.IsWindows())
            {
                Skip = "Requires Windows and Direct3D 12.";
            }
        }
    }
}
