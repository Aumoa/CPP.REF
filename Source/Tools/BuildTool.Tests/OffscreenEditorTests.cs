using BuildTool.Execution;
using BuildTool.ProjectModel;
using BuildTool.Rules;
using Xunit;
using Xunit.Abstractions;

namespace BuildTool.Tests;

public sealed class OffscreenEditorTests(ITestOutputHelper output)
{
    private const int Width = 1281;
    private const int Height = 720;

    [DesktopFact]
    [Trait("Category", "Graphics")]
    public async Task EditorWorkspaceHandlesInputAndRendersViews()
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
        File.Copy(Path.Combine(editor, "Tests", "OffscreenEditor.cpp"), Path.Combine(editor, "Private", "Main.cpp"));

        var manifest = fixture.WriteDefinitions();
        var platform = OperatingSystem.IsWindows() ? "Windows" : OperatingSystem.IsMacOS() ? "MacOS" : "Linux";
        var architecture = OperatingSystem.IsMacOS() ? "arm64" : "x64";
        var project = await EvaluatedProject.LoadAsync(manifest, "Test", platform, architecture);
        using var timeout = new CancellationTokenSource(TimeSpan.FromMinutes(4));
        await NativeBuilder.ExecuteAsync(project, BuildConfiguration.Debug, "build", "default", null, 4, timeout.Token);
        var binary = Path.Combine(fixture.Root, "Artifacts", "Bin", "Test", platform, architecture, "Debug",
            "libe.EditorEngine", OperatingSystem.IsWindows() ? "libe.EditorEngine.exe" : "libe.EditorEngine");

        var runDirectory = Path.Combine(fixture.Root, "Artifacts", "OffscreenEditor");
        Directory.CreateDirectory(runDirectory);
        await File.WriteAllTextAsync(Path.Combine(runDirectory, "Game.libeproj"), """
            { "schemaVersion": 3, "name": "Offscreen", "owner": "Game" }
            """, timeout.Token);
        var environment = new Dictionary<string, string>();
        foreach (var name in new[] { "DOTNET_ROOT", "VK_INSTANCE_LAYERS", "VK_LAYER_ENABLES", "VK_ICD_FILENAMES",
            "VK_DRIVER_FILES", "MTL_DEBUG_LAYER" })
        {
            if (Environment.GetEnvironmentVariable(name) is { } value)
            {
                environment[name] = value;
            }
        }

        var result = await new NativeCommand(binary, [], runDirectory, environment).RunAsync(timeout.Token);
        output.WriteLine(result);
        Assert.DoesNotContain("Validation Error", result, StringComparison.OrdinalIgnoreCase);
        Assert.DoesNotContain("VUID-", result, StringComparison.Ordinal);
        Assert.DoesNotContain("SYNC-HAZARD", result, StringComparison.Ordinal);
        Assert.DoesNotContain("failed assertion", result, StringComparison.OrdinalIgnoreCase);

        await VerifyWorkspace(runDirectory, timeout.Token);

        var saved = Path.Combine(runDirectory, "Assets", "Scenes", "RoundTrip.libeasset");
        var renamed = Path.Combine(runDirectory, "Assets", "Scenes", "RenamedScene.libeasset");
        File.Move(saved, renamed);
        File.Move(saved + ".meta", renamed + ".meta");
        await new NativeCommand(binary, ["Game.libeproj", "restore"], runDirectory, environment).RunAsync(timeout.Token);

        File.Delete(renamed);
        File.Delete(renamed + ".meta");
        await new NativeCommand(binary, ["Game.libeproj", "missing"], runDirectory, environment).RunAsync(timeout.Token);
    }

    private static async Task VerifyWorkspace(string directory, CancellationToken cancellationToken)
    {
        Task<EditorSmokeTest.WindowCapture> Read(string name) =>
            ReadCapture(directory, name, Width, Height, cancellationToken);

        var before = await Read("before");
        Assert.True(before.HasDefaultPaneWidths(), "The default pane widths changed.");
        Assert.True(before.HasCameraWorkspace(hasCameraActor: true), "The Game View camera did not draw.");
        Assert.True(before.HasOutlinerSceneHeader(), "The untitled scene heading was missing.");
        Assert.True(before.HasOutlinerActorAt(2) && before.HasStaticMeshBox(), "The added Box was missing from the workspace.");

        var scene = await Read("scene-view");
        Assert.True(scene.HasCameraWorkspace(hasCameraActor: true, sceneView: true), "Scene View did not draw.");
        Assert.True(scene.HasStaticMeshBox(), "The Box was missing from Scene View.");
        Assert.True(scene.TryGetGroundOrigin(out var originX), "Scene View is missing the grid origin or axes.");
        var preview = await Read("gizmo-preview");
        var cancelled = await Read("gizmo-cancelled");
        var committed = await Read("gizmo-committed");
        Assert.True(preview.IsOutlinerRowSelected(2) && preview.HasActorInspector(isActive: true),
            "Picking the Box did not propagate selection to Outliner and Properties.");
        Assert.False(cancelled.HasSamePositionText(preview), "Properties did not display the restored position after Escape.");
        Assert.True(committed.HasSamePositionText(preview), "Properties did not display the committed position after release.");

        var strafed = await Read("scene-view-strafed");
        Assert.True(strafed.TryGetGroundOrigin(out var movedX) && movedX < originX - 20,
            "Strafing the Scene View camera did not move the ground origin to the left.");
        var look = await Read("scene-view-look");
        Assert.True(look.HasCameraWorkspace(hasCameraActor: true, sceneView: true), "Scene View did not draw after mouse look.");
        Assert.True(Enumerable.Range(1, 5).Count(column =>
        {
            var x = column / 6.0;
            return Math.Abs(look.GetViewportBrightness(x, 0.18) - strafed.GetViewportBrightness(x, 0.18)) > 22;
        }) >= 2, "Mouse look did not change the Scene View sky.");
        var game = await Read("game-view");
        Assert.True(game.HasCameraWorkspace(hasCameraActor: true), "Game View did not draw after switching back.");
        Assert.Equal(before.GetViewportBrightness(0.5, 0.35), game.GetViewportBrightness(0.5, 0.35));
        Assert.True(game.HasStaticMeshBox(), "The Scene View controls affected the Game View camera.");

        var renamed = await Read("actor-renamed");
        Assert.True(renamed.HasActorInspector(isActive: true) && renamed.GetActorNameWidth() > before.GetActorNameWidth() + 15,
            "The renamed camera was not shown in the Outliner and Properties.");
        var inactive = await Read("actor-inactive");
        Assert.True(inactive.HasActorInspector(isActive: false) && inactive.GetActorNameWidth() == renamed.GetActorNameWidth(),
            "The camera edit was not cancelled or its disabled state was not shown.");
        Assert.True(inactive.HasCameraWorkspace(hasCameraActor: true, hasActiveCamera: false),
            "Disabling the camera did not show the no-camera view.");
        Assert.True((await Read("actor-active")).HasCameraWorkspace(hasCameraActor: true), "Re-enabling the camera did not restore Game View.");
        Assert.False((await Read("box-inactive")).HasStaticMeshBox(), "The disabled Box was still visible.");
        Assert.True((await Read("box-active")).HasStaticMeshBox(), "Re-enabling the Box did not restore its mesh.");

        Assert.True((await Read("menu")).HasOutlinerMenuAt(24, 92), "Right-clicking the Box did not open the Outliner menu.");
        var after = await Read("after");
        Assert.True(after.HasCameraWorkspace(hasCameraActor: true), "Deleting the Box interfered with the Game View camera.");
        Assert.False(after.HasOutlinerActorAt(1), "The deleted Box was still in the Outliner.");
        Assert.False(after.HasStaticMeshBox(), "The deleted Box was still rendered in the Game View.");

        var boxAdded = await Read("box-added");
        Assert.True(boxAdded.HasOutlinerActorAt(1) && boxAdded.HasActorInspector(isActive: true), "The created Box was not shown and selected.");

        var cameraAdded = await Read("camera-added");
        Assert.True(cameraAdded.HasOutlinerActorAt(1) && cameraAdded.HasActorInspector(isActive: true), "The new camera was not shown and selected.");
        var fallback = await Read("camera-fallback");
        Assert.True(fallback.HasOutlinerActorAt(0) && !fallback.HasOutlinerActorAt(1), "The old camera was still in the Outliner.");
        Assert.True(fallback.HasCameraWorkspace(hasCameraActor: true), "Game View did not render from the replacement camera.");
        Assert.True((await Read("no-camera")).HasCameraWorkspace(hasCameraActor: false), "The empty scene did not show the no-camera view.");

        Assert.True(before.TryGetSplitters(out var initial));
        var reordered = await Read("tab-reordered");
        var viewportLeft = initial.Left + EditorSmokeTest.WindowCapture.SplitterWidth;
        Assert.True(reordered.HasActiveTabAt(viewportLeft + 120) && !reordered.HasActiveTabAt(viewportLeft + 8),
            "The dragged tab did not become active in its new position.");
        Assert.True((await Read("left-splitter")).TryGetSplitters(out var left));
        Assert.InRange(left.Left - initial.Left, 63, 65);
        Assert.True((await Read("right-splitter")).TryGetSplitters(out var right));
        Assert.Equal(left.Left, right.Left);
        Assert.InRange(left.Right - right.Right, 51, 53);
        var small = await ReadCapture(directory, "small", 640, 480, cancellationToken);
        Assert.True(small.TryGetSplitters(out var compact));
        Assert.True(small.Width - compact.Right - EditorSmokeTest.WindowCapture.SplitterWidth >= 216,
            "The Properties pane shrank below its minimum width.");
    }

    private static async Task<EditorSmokeTest.WindowCapture> ReadCapture(string directory, string name,
        int width, int height, CancellationToken cancellationToken)
    {
        var rgba = await File.ReadAllBytesAsync(Path.Combine(directory, name + ".rgba"), cancellationToken);
        Assert.Equal(width * height * 4, rgba.Length);
        var rgb = new byte[width * height * 3];
        for (var pixel = 0; pixel < width * height; ++pixel)
        {
            rgba.AsSpan(pixel * 4, 3).CopyTo(rgb.AsSpan(pixel * 3, 3));
        }

        return new EditorSmokeTest.WindowCapture(width, height, rgb);
    }

    private sealed class DesktopFactAttribute : FactAttribute
    {
        public DesktopFactAttribute()
        {
            if (!OperatingSystem.IsWindows() && !OperatingSystem.IsLinux() && !OperatingSystem.IsMacOS())
            {
                Skip = "Requires a supported desktop graphics backend.";
            }
        }
    }
}
