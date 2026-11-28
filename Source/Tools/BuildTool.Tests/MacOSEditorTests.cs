using System.Buffers.Binary;
using BuildTool.Execution;
using BuildTool.ProjectModel;
using BuildTool.Rules;
using Xunit;
using Xunit.Abstractions;

namespace BuildTool.Tests;

public sealed class MacOSEditorTests(ITestOutputHelper output)
{
    [MacOSTheory(requireGui: true, requirePixels: true)]
    [InlineData(BuildConfiguration.Debug)]
    [InlineData(BuildConfiguration.Release)]
    [Trait("Category", "Graphics")]
    public async Task ProductionLaunchRendersEditorAndCloses(BuildConfiguration configuration)
    {
        using var fixture = new GenerationFixture();
        fixture.CopyEngineRuntime();
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = "WindowedExecutable";
        fixture.Targets["Targets/Test.Target.json"]["entryModule"] = "libe.EditorEngine";
        fixture.Targets["Targets/Test.Target.json"]["scriptEntryPoint"] = "libe.EditorStartup";
        var repository = FindRepository();
        var source = Path.Combine(repository, "Source", "Editor", "EditorEngine");
        var destination = Path.Combine(fixture.Root, "Source", "Editor", "EditorEngine");
        foreach (var file in Directory.EnumerateFiles(source, "*", SearchOption.AllDirectories))
        {
            var copy = Path.Combine(destination, Path.GetRelativePath(source, file));
            Directory.CreateDirectory(Path.GetDirectoryName(copy)!);
            File.Copy(file, copy);
        }

        File.Copy(Path.Combine(fixture.Root, "Source", "Runtime", "Engine", "Tests", "MacOSEditorSmoke.mm"),
            Path.Combine(destination, "Private", "Main.mm"));
        // Replace only the entry point to drive native window operations from the owning UI thread.
        // LaunchApplication and every Engine/renderer/backend source remain production inputs.
        var launchRule = Path.Combine(fixture.Root, "Source", "Runtime", "Launch", "Launch.Module.cs");
        var rule = await File.ReadAllTextAsync(launchRule);
        var begin = rule.IndexOf("        SourceDirectories =", StringComparison.Ordinal);
        var end = rule.IndexOf("        PrivateDefinitions =", begin, StringComparison.Ordinal);
        Assert.True(begin >= 0 && end > begin);
        await File.WriteAllTextAsync(launchRule, rule[..begin] + "        SourceDirectories = [\"Private\"],\n" + rule[end..]);
        (await fixture.GenerateAsync("Test", "--platform", "MacOS", "--architecture", "arm64")).AssertSuccess();
        var project = await EvaluatedProject.LoadAsync(fixture.ManifestPath, "Test", "MacOS", "arm64");
        using var timeout = new CancellationTokenSource(TimeSpan.FromMinutes(4));
        await NativeBuilder.ExecuteAsync(project, configuration, "build", "default", null, 4, timeout.Token);
        var current = await NativeBuilder.ExecuteAsync(project, configuration, "build", "default", null, 4, timeout.Token);
        Assert.Equal(0, current.Compiled);
        Assert.Equal(0, current.Linked);
        var binary = Path.Combine(fixture.Root, "Artifacts", "Bin", "Test", "MacOS", "arm64", configuration.ToString(),
            "libe.EditorEngine", "libe.EditorEngine");
        var captures = Path.Combine(AppContext.BaseDirectory, "MacOSEditorCaptures", configuration.ToString());
        var gameManifest = Path.Combine(fixture.Root, "Chess.libeproj");
        await File.WriteAllTextAsync(gameManifest, """
            { "schemaVersion": 3, "name": "Chess", "owner": "Game" }
            """, timeout.Token);
        var result = await new NativeCommand(binary, [captures, "--project", gameManifest], Path.GetTempPath(), new Dictionary<string, string>
        {
            ["MTL_DEBUG_LAYER"] = "1",
        }).RunAsync(timeout.Token);
        output.WriteLine(result);
        Assert.Contains("MACOS_EDITOR_PASS", result);
        Assert.Contains("Opened game project 'Chess'", result);
        Assert.Equal(27, result.Split("EDITOR_PIXELS_PASS:", StringSplitOptions.None).Length - 1);
        Assert.DoesNotContain("Validation Error", result, StringComparison.OrdinalIgnoreCase);
        Assert.DoesNotContain("failed assertion", result, StringComparison.OrdinalIgnoreCase);
        var savedLayoutPath = Path.Combine(fixture.Root, "Artifacts", "Editor", "Chess.MacOS.layout");
        var savedLayout = await File.ReadAllTextAsync(savedLayoutPath, timeout.Token);
        var restored = await new NativeCommand(binary, [captures, "--project", gameManifest, "--verify-restored-layout"],
            Path.GetTempPath(), new Dictionary<string, string>
            {
                ["MTL_DEBUG_LAYER"] = "1",
            }).RunAsync(timeout.Token);
        Assert.Contains("layout-reopened-floating.png", restored);
        Assert.DoesNotContain("Could not restore the editor layout", restored);
        Assert.DoesNotContain("Could not save the editor layout", restored);
        Assert.Equal(savedLayout, await File.ReadAllTextAsync(savedLayoutPath, timeout.Token));

        var handles = new Dictionary<string, (int Left, int Right)>();
        var sceneBrightness = 0;
        var originX = 0;
        EditorSmokeTest.WindowCapture? picked = null;
        foreach (var name in new[]
        {
            "initial", "resized-small", "resized-large", "restored", "left-splitter-dragged", "right-splitter-dragged",
            "scene-view", "scene-view-strafed", "scene-view-look",
            "scene-view-picked", "gizmo-committed", "scene-view-cleared",
            "actor-inspector", "actor-inactive",
            "outliner-menu", "box-deleted", "box-added",
            "tab-reorder-preview", "tab-reordered", "tab-transfer-preview", "tab-transferred",
            "tab-split-bottom", "tab-split-collapsed", "tab-floating", "tab-redocked", "default-group-collapsed",
        })
        {
            var bytes = await File.ReadAllBytesAsync(Path.Combine(captures, name + ".rgb"), timeout.Token);
            var width = BinaryPrimitives.ReadInt32LittleEndian(bytes);
            var height = BinaryPrimitives.ReadInt32LittleEndian(bytes.AsSpan(4));
            Assert.Equal(8 + checked(width * height * 3), bytes.Length);
            var frame = new EditorSmokeTest.WindowCapture(width, height, bytes[8..]);
            if (name == "initial")
            {
                Assert.True(frame.HasDefaultPaneWidths(), "The default Outliner and Properties widths did not match.");
            }
            if (name == "default-group-collapsed")
            {
                Assert.True(!frame.TryGetSplitters(out _) && frame.HasActiveTabAt(20),
                    "The default left group did not collapse after its last tab moved away.");
                continue;
            }

            if (name == "tab-floating")
            {
                Assert.True(frame.HasActiveTabAt(15) && frame.GetBrightnessAt(width / 2, 100) > 280,
                    "Game View did not render in its floating window.");
                continue;
            }

            if (name.StartsWith("tab-", StringComparison.Ordinal))
            {
                Assert.True(frame.TryGetSplitters(out var tabSplitters));
                var viewportLeft = tabSplitters.Left + EditorSmokeTest.WindowCapture.SplitterWidth;
                var valid = name switch
                {
                    "tab-reorder-preview" => frame.HasTabDropMarker(viewportLeft + 150, viewportLeft + 215),
                    "tab-reordered" => frame.HasActiveTabAt(viewportLeft + 120) && !frame.HasActiveTabAt(viewportLeft + 8),
                    "tab-transfer-preview" => frame.HasTabDropMarker(122, 145),
                    "tab-transferred" => frame.HasActiveTabAt(150) && frame.HasActiveTabAt(viewportLeft + 8) &&
                        frame.TryGetTranslationHandle(1, out _) && frame.GetBrightnessAt(150, 120) > 280,
                    "tab-split-bottom" => frame.HasActiveTabAt(viewportLeft + 20,
                        (height + EditorSmokeTest.WindowCapture.SplitterWidth) / 2 + 29),
                    "tab-split-collapsed" => frame.HasActiveTabAt(tabSplitters.Right + 24),
                    "tab-redocked" => frame.HasActiveTabAt(tabSplitters.Right + 24) &&
                        frame.GetBrightnessAt(tabSplitters.Right + 90, 130) > 280,
                    _ => false,
                };
                Assert.True(valid, $"Editor tab drag pixels did not match in {name}.");
                continue;
            }

            var sceneView = name.StartsWith("scene-view", StringComparison.Ordinal) || name == "gizmo-committed";
            var isActive = name != "actor-inactive";
            Assert.True(frame.HasCameraWorkspace(hasCameraActor: true, sceneView, hasActiveCamera: isActive),
                $"Editor workspace pixels did not match in {name} ({width}x{height}).");
            if (name is "initial" or "scene-view" or "restored")
            {
                Assert.True(frame.HasStaticMeshBox(), $"The static mesh was not visible in {name}.");
            }
            if (name.StartsWith("actor-", StringComparison.Ordinal))
            {
                Assert.True(frame.HasActorInspector(isActive), $"Actor Inspector pixels did not match in {name}.");
            }
            if (name == "outliner-menu")
            {
                Assert.True(frame.HasOutlinerMenuAt(24, 70), "The Outliner context menu did not open.");
            }
            if (name == "box-deleted")
            {
                Assert.False(frame.HasOutlinerActorAt(1) || frame.HasStaticMeshBox(), "The deleted Box was still visible.");
            }
            if (name == "box-added")
            {
                Assert.True(frame.HasOutlinerActorAt(1) && frame.HasStaticMeshBox(), "The new Box was not visible.");
            }
            if (name == "scene-view")
            {
                sceneBrightness = frame.GetViewportBrightness(0.5, 0.18);
                Assert.True(frame.TryGetGroundOrigin(out originX), "Scene View must show the origin and both axes.");
            }
            if (name == "scene-view-picked")
            {
                Assert.True(frame.IsOutlinerRowSelected(1) && frame.HasActorInspector(isActive: true),
                    "Clicking the Box did not select it in the Outliner and Properties.");
                Assert.True(Enumerable.Range(0, 3).All(axis => frame.TryGetTranslationHandle(axis, out _)),
                    "The three translation handles were not visible.");
                picked = frame;
            }
            if (name == "gizmo-committed")
            {
                Assert.True(frame.IsOutlinerRowSelected(1) && !frame.HasSamePositionText(picked!),
                    "The gizmo drag did not update the selected Actor's displayed position.");
            }
            if (name == "scene-view-cleared")
            {
                Assert.False(frame.IsOutlinerRowSelected(1) || frame.HasActorInspector(isActive: true),
                    "Clicking empty space left the Box selected.");
            }
            if (name == "scene-view-strafed")
            {
                Assert.True(frame.TryGetGroundOrigin(out var movedX) && movedX < originX - 15,
                    "Scene View strafe did not move the ground reference to the left.");
            }
            if (name == "scene-view-look")
            {
                Assert.True(Math.Abs(frame.GetViewportBrightness(0.5, 0.18) - sceneBrightness) > 45,
                    "Scene View look did not change the visible sky.");
            }
            Assert.True(frame.TryGetSplitters(out var splitters));
            handles.Add(name, splitters);
        }

        var restoredHandles = handles["restored"];
        var leftDragged = handles["left-splitter-dragged"];
        var rightDragged = handles["right-splitter-dragged"];
        Assert.InRange(leftDragged.Left - restoredHandles.Left, 47, 49);
        Assert.Equal(leftDragged.Left, rightDragged.Left);
        Assert.InRange(leftDragged.Right - rightDragged.Right, 31, 33);
    }

    private static string FindRepository()
    {
        var directory = new DirectoryInfo(AppContext.BaseDirectory);
        while (directory is not null && !File.Exists(Path.Combine(directory.FullName, "libeEngine.libeproj")))
        {
            directory = directory.Parent;
        }
        return directory?.FullName ?? throw new InvalidOperationException("Cannot find engine sources.");
    }
}
