using System.Diagnostics;
using System.Text.Json;

namespace EditorSmokeTest;

internal static class Program
{
    private static async Task<int> Main(string[] args)
    {
        if (args.Length is < 1 or > 3)
        {
            Console.Error.WriteLine("EditorSmokeTest <editor-executable> [capture-directory [game-manifest]]");
            return 1;
        }

        using var process = new Process
        {
            StartInfo = new ProcessStartInfo(Path.GetFullPath(args[0]))
            {
                UseShellExecute = false,
                RedirectStandardError = true,
                RedirectStandardOutput = true,
                WorkingDirectory = Path.GetTempPath(),
            },
        };
        var project = args.Length == 3 ? Path.GetFullPath(args[2]) : null;
        if (project is not null)
        {
            var fixture = Path.Combine(Path.GetFullPath(args[1]), "LayoutFixtures", Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(fixture);
            var isolatedManifest = Path.Combine(fixture, Path.GetFileName(project));
            File.Copy(project, isolatedManifest);
            project = isolatedManifest;
            process.StartInfo.ArgumentList.Add("--project");
            process.StartInfo.ArgumentList.Add(project);
        }

        var started = false;
        try
        {
            started = process.Start();
            var standardError = process.StandardError.ReadToEndAsync();
            var standardOutput = process.StandardOutput.ReadToEndAsync();
            var earlierDiagnostics = string.Empty;
            async Task<string> ReadDiagnostics() => earlierDiagnostics + (await standardError) + (await standardOutput);
            using WindowProbe probe = OperatingSystem.IsWindows() ? new WindowsWindowProbe() : new LinuxWindowProbe();
            var timeout = Stopwatch.StartNew();
            while (!probe.Find(process.Id))
            {
                if (process.HasExited)
                {
                    throw new InvalidOperationException($"Editor exited before opening a window: {process.ExitCode} {await ReadDiagnostics()}");
                }

                if (timeout.Elapsed > TimeSpan.FromSeconds(15))
                {
                    throw new TimeoutException("Editor window was not mapped within 15 seconds.");
                }

                await Task.Delay(50);
            }

            var expectedTitle = "libeEngine Editor";
            if (project is not null)
            {
                using var definition = JsonDocument.Parse(File.ReadAllText(project));
                expectedTitle = definition.RootElement.GetProperty("name").GetString() + " - Editor";
            }

            var title = probe.GetTitle();
            if (title != expectedTitle)
            {
                throw new InvalidOperationException($"Expected window title '{expectedTitle}', got '{title}'.");
            }

            var original = probe.GetSize();
            if (original.Width <= 0 || original.Height <= 0)
            {
                throw new InvalidOperationException("The window has no visible client area.");
            }

            string captures;
            if (args.Length >= 2)
            {
                captures = Path.GetFullPath(args[1]);
            }
            else
            {
                var root = new DirectoryInfo(Path.GetDirectoryName(Path.GetFullPath(args[0]))!);
                while (root is not null && !Directory.EnumerateFiles(root.FullName)
                    .Any(path => Path.GetExtension(path).Equals(".libeproj", StringComparison.OrdinalIgnoreCase)))
                {
                    root = root.Parent;
                }

                if (root is null)
                {
                    throw new InvalidOperationException("Specify a capture directory when the editor is outside a libe project.");
                }

                captures = Path.Combine(root.FullName, "Artifacts", "Tests", "EditorSmokeTest", OperatingSystem.IsWindows() ? "Windows" : "Linux");
            }

            async Task<WindowCapture> CaptureFrame(string name, Func<WindowCapture, bool>? check = null,
                bool sceneView = false, bool hasActiveCamera = true, bool requireDefaultWorkspace = true)
            {
                timeout.Restart();
                while (true)
                {
                    if (process.HasExited)
                    {
                        throw new InvalidOperationException($"Editor exited during {name}: {process.ExitCode} {await ReadDiagnostics()}");
                    }

                    var capture = probe.Capture();
                    if ((!requireDefaultWorkspace || capture.HasCameraWorkspace(project is not null, sceneView, hasActiveCamera)) &&
                        (check is null || check(capture)))
                    {
                        capture.Save(Path.Combine(captures, name + ".png"));
                        return capture;
                    }

                    if (timeout.Elapsed > TimeSpan.FromSeconds(10))
                    {
                        capture.Save(Path.Combine(captures, name + "-failed.png"));
                        throw new TimeoutException($"Expected editor layout, viewport pixels or splitter position was not visible during {name}.");
                    }

                    await Task.Delay(100);
                }
            }

            var initialFrame = await CaptureFrame("initial", frame =>
                frame.HasDefaultPaneWidths() && frame.HasStaticMeshBox() == (project is not null));
            initialFrame.TryGetSplitters(out var initial);

            // Outliner and the managed example are tabs in the same group.
            var scriptTabX = 108;
            probe.Click(scriptTabX, 14);
            await CaptureFrame("script-window-open", frame => frame.HasScriptWindowContent(), requireDefaultWorkspace: false);
            // Keep a second tab in Properties while exercising temporary viewport splits.
            const int tabY = 14;
            var propertiesTabX = initial.Right + 28;
            var scriptDestination = initial.Right + 160;
            probe.BeginPointerDrag(scriptTabX, tabY, scriptDestination - scriptTabX);
            probe.EndPointerDrag(scriptDestination, tabY);
            probe.Click(propertiesTabX, tabY);
            await CaptureFrame("script-window-transferred", frame => !frame.HasScriptTabTitle());

            var viewportLeft = initial.Left + WindowCapture.SplitterWidth;
            var middleY = initialFrame.Height / 2;
            probe.BeginPointerDrag(viewportLeft + 20, tabY, 210);
            await CaptureFrame("tab-reorder-preview", frame =>
                frame.HasTabDropMarker(viewportLeft + 150, viewportLeft + 215));
            if (probe is WindowsWindowProbe windows)
            {
                windows.LosePointerCapture();
            }
            else
            {
                probe.FinishTextEdit(cancel: true);
            }
            probe.EndPointerDrag(viewportLeft + 230, tabY);
            await CaptureFrame("tab-reorder-cancelled", frame =>
                !frame.HasTabDropMarker(viewportLeft, initial.Right));

            probe.BeginPointerDrag(viewportLeft + 20, tabY, 210);
            probe.EndPointerDrag(viewportLeft + 230, tabY);
            await CaptureFrame("tab-reordered", frame => frame.HasActiveTabAt(viewportLeft + 120) &&
                !frame.HasActiveTabAt(viewportLeft + 8), requireDefaultWorkspace: false);

            probe.BeginPointerDrag(viewportLeft + 120, tabY, 160 - (viewportLeft + 120), middleY - tabY);
            await CaptureFrame("tab-transfer-preview", frame => frame.HasTabDropMarker(60, 95),
                requireDefaultWorkspace: false);
            probe.EndPointerDrag(160, middleY);
            await CaptureFrame("tab-transferred", frame =>
                frame.HasActiveTabAt(105) && frame.HasActiveTabAt(viewportLeft + 8) &&
                frame.TryGetGroundOrigin(out _) &&
                (project is not null ? frame.GetBrightnessAt(150, 120) > 280 : frame.GetBrightnessAt(150, 120) < 20),
                requireDefaultWorkspace: false);

            probe.BeginPointerDrag(105, tabY, viewportLeft + 8 - 105);
            probe.EndPointerDrag(viewportLeft + 8, tabY);
            await CaptureFrame("tab-transfer-returned", frame => frame.HasActiveTabAt(viewportLeft + 8));

            var viewCenterX = (viewportLeft + initial.Right) / 2;
            var splitDropY = initialFrame.Height - 30;
            probe.BeginPointerDrag(propertiesTabX, tabY, viewCenterX - propertiesTabX, splitDropY - tabY);
            await CaptureFrame("tab-split-preview", frame =>
                frame.GetBrightnessAt(viewportLeft + 30, splitDropY) >
                    initialFrame.GetBrightnessAt(viewportLeft + 30, splitDropY) + 40,
                requireDefaultWorkspace: false);
            probe.EndPointerDrag(viewCenterX, splitDropY);
            var splitTabTop = (initialFrame.Height + WindowCapture.SplitterWidth) / 2;
            await CaptureFrame("tab-split-bottom", frame =>
                frame.HasActiveTabAt(viewportLeft + 20, splitTabTop + 29), requireDefaultWorkspace: false);
            var splitTabY = splitTabTop + tabY;
            probe.BeginPointerDrag(viewportLeft + 20, splitTabY, propertiesTabX - viewportLeft - 20, tabY - splitTabY);
            probe.EndPointerDrag(propertiesTabX, tabY);
            await CaptureFrame("tab-split-collapsed");

            var mainOrigin = probe.GetScreenOrigin();
            const int outsideX = -64;
            const int outsideY = 180;
            probe.BeginPointerDrag(viewportLeft + 20, tabY, outsideX - viewportLeft - 20, outsideY - tabY);
            using (WindowProbe preview = OperatingSystem.IsWindows() ? new WindowsWindowProbe() : new LinuxWindowProbe())
            {
                async Task WaitForPreview(Func<bool> matches)
                {
                    timeout.Restart();
                    while (!matches())
                    {
                        if (timeout.Elapsed > TimeSpan.FromSeconds(5))
                        {
                            throw new TimeoutException("The native tab drag preview did not update.");
                        }
                        await Task.Delay(50);
                    }
                }

                const string previewTitle = "Move tab";
                await WaitForPreview(() => preview.Find(process.Id, previewTitle));
                var first = preview.GetScreenOrigin();
                probe.MovePointerDrag(outsideX, outsideY + 36);
                await WaitForPreview(() => preview.Find(process.Id, previewTitle) && preview.GetScreenOrigin().Y != first.Y);
                probe.MovePointerDrag(viewportLeft + 20, tabY);
                await WaitForPreview(() => !preview.Find(process.Id, previewTitle));
                probe.MovePointerDrag(outsideX, outsideY);
                await WaitForPreview(() => preview.Find(process.Id, previewTitle));
            }
            probe.EndPointerDrag(outsideX, outsideY);
            using (WindowProbe floating = OperatingSystem.IsWindows() ? new WindowsWindowProbe() : new LinuxWindowProbe())
            {
                timeout.Restart();
                bool visible = false;
                while (timeout.Elapsed < TimeSpan.FromSeconds(10))
                {
                    if (process.HasExited)
                    {
                        throw new InvalidOperationException($"Editor exited while detaching a tab: {await ReadDiagnostics()}");
                    }
                    if (floating.Find(process.Id, "libeEngine - Floating"))
                    {
                        var frame = floating.Capture();
                        var brightness = frame.GetBrightnessAt(frame.Width / 2, 100);
                        if (frame.HasActiveTabAt(15) && (project is not null ? brightness > 280 : brightness < 20))
                        {
                            frame.Save(Path.Combine(captures, "tab-floating.png"));
                            visible = true;
                            break;
                        }
                    }
                    await Task.Delay(100);
                }
                if (!visible)
                {
                    throw new TimeoutException("Floating Game View did not render into a second native window.");
                }

                var origin = floating.GetScreenOrigin();
                var dockX = mainOrigin.X + initial.Right + 16 - origin.X;
                var dockY = mainOrigin.Y + tabY - origin.Y;
                floating.BeginPointerDrag(20, tabY, dockX - 20, dockY - tabY);
                floating.EndPointerDrag(dockX, dockY);
                await CaptureFrame("tab-redocked", frame =>
                    !floating.Find(process.Id, "libeEngine - Floating") && !floating.Find(process.Id, "Move tab") &&
                    frame.HasActiveTabAt(initial.Right + 16) &&
                    (project is not null ? frame.GetBrightnessAt(initial.Right + 110, 120) > 280 :
                        frame.GetBrightnessAt(initial.Right + 110, 120) < 20),
                    requireDefaultWorkspace: false);
            }

            var gameOnRightX = initial.Right + 16;
            probe.BeginPointerDrag(gameOnRightX, tabY, viewportLeft + 8 - gameOnRightX);
            probe.EndPointerDrag(viewportLeft + 8, tabY);
            await CaptureFrame("tab-workspace-restored");
            probe.CloseTab(initial.Right + 112, tabY);
            await CaptureFrame("script-window-closed", frame =>
                !frame.HasTabLabel(initial.Right + 96, initial.Right + 146) &&
                frame.HasOutlinerActorAt(0) == (project is not null));

            probe.Click(initial.Left + WindowCapture.SplitterWidth + 115, 14);
            var scene = await CaptureFrame("scene-view", frame =>
                frame.TryGetGroundOrigin(out _) && frame.HasStaticMeshBox() == (project is not null), sceneView: true);
            scene.TryGetGroundOrigin(out var originX);
            var viewX = (initial.Left + initial.Right) / 2;
            var viewY = scene.Height / 2;
            if (project is not null)
            {
                if (!scene.TryGetStaticMeshPixel(out var box))
                {
                    throw new InvalidOperationException("No static mesh pixel was available for the picking probe.");
                }

                probe.Click(box.X, box.Y);
                var selected = await CaptureFrame("scene-view-picked", frame =>
                    frame.IsOutlinerRowSelected(1) && frame.HasActorInspector(isActive: true), sceneView: true);
                foreach (var (axis, deltaX, deltaY) in new[] { (0, 42, 0), (1, 0, -37), (2, 10, 31) })
                {
                    if (!selected.TryGetTranslationHandle(axis, out var handle))
                    {
                        throw new InvalidOperationException($"Translation handle {axis} was not visible.");
                    }

                    probe.BeginPointerDrag(handle.X, handle.Y, deltaX, deltaY);
                    var preview = await CaptureFrame($"gizmo-axis-{axis}-drag", frame =>
                        frame.IsOutlinerRowSelected(1) && !frame.HasSamePositionText(selected), sceneView: true);
                    if (axis == 2)
                    {
                        probe.EndPointerDrag(handle.X + deltaX, handle.Y + deltaY);
                        await CaptureFrame("gizmo-committed", frame => frame.HasSamePositionText(preview), sceneView: true);
                    }
                    else
                    {
                        probe.FinishTextEdit(cancel: true);
                        await CaptureFrame($"gizmo-axis-{axis}-cancelled", frame =>
                            frame.HasSamePositionText(selected), sceneView: true);
                        probe.EndPointerDrag(handle.X + deltaX, handle.Y + deltaY);
                    }
                }
                probe.Click(initial.Left + 12, 14);
                await CaptureFrame("game-view-with-selection", frame =>
                    frame.IsOutlinerRowSelected(1) && frame.HasActorInspector(isActive: true) &&
                    !Enumerable.Range(0, 3).Any(axis => frame.TryGetTranslationHandle(axis, out _)));
                probe.Click(initial.Left + WindowCapture.SplitterWidth + 115, 14);
                await CaptureFrame("scene-view-selection-restored", frame =>
                    frame.IsOutlinerRowSelected(1) && frame.HasActorInspector(isActive: true) &&
                    Enumerable.Range(0, 3).All(axis => frame.TryGetTranslationHandle(axis, out _)), sceneView: true);

                probe.Click(viewX, 65);
                await CaptureFrame("scene-view-cleared", frame =>
                    !frame.IsOutlinerRowSelected(1) && !frame.HasActorInspector(isActive: true), sceneView: true);
            }

            probe.SetStrafeRight(viewX, viewY, down: true);
            try
            {
                await Task.Delay(200);
            }
            finally
            {
                probe.SetStrafeRight(viewX, viewY, down: false);
            }
            await CaptureFrame("scene-view-strafed", frame =>
                frame.TryGetGroundOrigin(out var movedX) && movedX < originX - 20, sceneView: true);
            probe.Look(viewX, viewY, -100);
            await CaptureFrame("scene-view-look", frame =>
                Enumerable.Range(1, 5).Count(column =>
                {
                    var x = column / 6.0;
                    return Math.Abs(frame.GetViewportBrightness(x, 0.18) - scene.GetViewportBrightness(x, 0.18)) > 22;
                }) >= 2, sceneView: true);
            probe.Click(initial.Left + 12, 14);
            await CaptureFrame("game-view", frame =>
                frame.GetViewportBrightness(0.5, 0.35) == initialFrame.GetViewportBrightness(0.5, 0.35));

            if (project is not null)
            {
                var nameWidth = initialFrame.GetActorNameWidth();
                var fieldX = initialFrame.Width - 80;
                var checkboxX = initial.Right + WindowCapture.SplitterWidth + 20;
                probe.Click(36, 46);
                probe.Click(fieldX, 48);
                probe.TypeText("inspection camera");
                probe.FinishTextEdit(cancel: false);
                var renamed = await CaptureFrame("actor-renamed", frame =>
                    frame.HasActorInspector(isActive: true) && frame.GetActorNameWidth() > nameWidth + 15);

                probe.Click(fieldX, 48);
                probe.TypeText("x");
                probe.FinishTextEdit(cancel: true);
                probe.Click(checkboxX, 53);
                await CaptureFrame("actor-inactive",
                    frame => frame.HasActorInspector(isActive: false) && frame.GetActorNameWidth() == renamed.GetActorNameWidth(),
                    hasActiveCamera: false);
                probe.Click(checkboxX, 53);
                await CaptureFrame("actor-active", frame => frame.HasActorInspector(isActive: true));

                probe.Click(36, 70);
                probe.Click(checkboxX, 53);
                await CaptureFrame("box-inactive", frame => frame.HasActorInspector(isActive: false) && !frame.HasStaticMeshBox());
                probe.Click(checkboxX, 53);
                await CaptureFrame("box-active", frame => frame.HasActorInspector(isActive: true) && frame.HasStaticMeshBox());

                probe.Click(24, 70, rightButton: true);
                await CaptureFrame("outliner-menu", frame => frame.HasOutlinerMenuAt(24, 70));
                probe.Click(44, 172);
                await CaptureFrame("box-deleted", frame => !frame.HasOutlinerActorAt(1) && !frame.HasStaticMeshBox());

                for (var item = 0; item < 3; ++item)
                {
                    probe.Click(24, 120, rightButton: true);
                    probe.Click(44, 134 + item * 22);
                    await CaptureFrame($"primitive-{item}-added", frame =>
                        frame.HasOutlinerActorAt(1) && frame.HasActorInspector(isActive: true));
                    probe.Click(24, 70, rightButton: true);
                    probe.Click(44, 172);
                    await CaptureFrame($"primitive-{item}-deleted", frame => !frame.HasOutlinerActorAt(1));
                }

                probe.Click(24, 120, rightButton: true);
                probe.Click(44, 200);
                await CaptureFrame("camera-added", frame => frame.HasOutlinerActorAt(1) && frame.HasActorInspector(isActive: true));
                probe.Click(24, 46, rightButton: true);
                probe.Click(44, 148);
                await CaptureFrame("camera-fallback", frame => frame.HasOutlinerActorAt(0) && !frame.HasOutlinerActorAt(1));
            }

            probe.DragPointer(initial.Left + WindowCapture.SplitterWidth / 2, initialFrame.Height / 2, 64);
            var leftFrame = await CaptureFrame("left-splitter-dragged", frame =>
                frame.TryGetSplitters(out var handles) && Math.Abs(handles.Left - initial.Left - 64) <= 1);
            leftFrame.TryGetSplitters(out var leftDragged);
            probe.DragPointer(leftDragged.Right + WindowCapture.SplitterWidth / 2, leftFrame.Height / 2, -52);
            await CaptureFrame("right-splitter-dragged", frame =>
                frame.TryGetSplitters(out var handles) && handles.Left == leftDragged.Left &&
                Math.Abs(handles.Right - leftDragged.Right + 52) <= 1);
            foreach (var size in new[]
            {
                (960, 600), (640, 480), (1100, 700)
            })
            {
                var previous = probe.GetSize();
                probe.Resize(size.Item1, size.Item2);
                timeout.Restart();
                while (probe.GetSize() == previous)
                {
                    if (timeout.Elapsed > TimeSpan.FromSeconds(5))
                    {
                        throw new TimeoutException("The window did not resize.");
                    }

                    await Task.Delay(50);
                }

                var resized = await CaptureFrame($"resized-{size.Item1}x{size.Item2}");
                if (size.Item1 == 640)
                {
                    if (!resized.TryGetSplitters(out var handles) || resized.Width - handles.Right - WindowCapture.SplitterWidth < 216)
                    {
                        throw new InvalidOperationException("The Properties pane shrank below its configured minimum.");
                    }
                }
            }

            probe.SetSuspended(true);
            timeout.Restart();
            while (!probe.IsSuspended())
            {
                if (timeout.Elapsed > TimeSpan.FromSeconds(5))
                {
                    throw new TimeoutException("The window did not suspend.");
                }

                await Task.Delay(50);
            }

            // Uncapped visible rendering may use a full core. A suspended editor must still wait.
            await Task.Delay(200);
            process.Refresh();
            var cpu = process.TotalProcessorTime;
            await Task.Delay(800);
            process.Refresh();
            var idleCpu = process.TotalProcessorTime - cpu;
            if (idleCpu > TimeSpan.FromMilliseconds(400))
            {
                throw new InvalidOperationException($"Editor appears to be spinning while suspended: {idleCpu.TotalMilliseconds:F0}ms CPU/800ms.");
            }

            probe.SetSuspended(false);
            timeout.Restart();
            while (probe.IsSuspended())
            {
                if (timeout.Elapsed > TimeSpan.FromSeconds(5))
                {
                    throw new TimeoutException("The window did not restore.");
                }

                await Task.Delay(50);
            }

            var restored = await CaptureFrame("restored");
            if (project is not null)
            {
                restored.TryGetSplitters(out var before);
                var gameTabX = before.Left + WindowCapture.SplitterWidth + 20;
                probe.BeginPointerDrag(gameTabX, tabY, outsideX - gameTabX, outsideY - tabY);
                probe.EndPointerDrag(outsideX, outsideY);
                using WindowProbe savedFloat = OperatingSystem.IsWindows() ? new WindowsWindowProbe() : new LinuxWindowProbe();
                await CaptureFrame("layout-before-restart", frame => savedFloat.Find(process.Id, "libeEngine - Floating") &&
                    frame.TryGetSplitters(out var handles) && handles == before,
                    requireDefaultWorkspace: false);
                savedFloat.Resize(448, 330);
                await CaptureFrame("floating-before-restart", _ => savedFloat.GetSize().Width is >= 410 and <= 448 &&
                    savedFloat.GetSize().Height is >= 280 and <= 330, requireDefaultWorkspace: false);
                var savedSize = savedFloat.GetSize();
                var savedOrigin = savedFloat.GetScreenOrigin();

                probe.Close();
                using (var closing = new CancellationTokenSource(TimeSpan.FromSeconds(10)))
                {
                    await process.WaitForExitAsync(closing.Token);
                }
                if (process.ExitCode != 0)
                {
                    throw new InvalidOperationException($"Editor failed while saving the layout: {await ReadDiagnostics()}");
                }
                earlierDiagnostics = await ReadDiagnostics();
                var platform = OperatingSystem.IsWindows() ? "Windows" : "Linux";
                var layoutPath = Path.Combine(Path.GetDirectoryName(project)!, "Artifacts", "Editor",
                    $"{Path.GetFileNameWithoutExtension(project)}.{platform}.layout");
                if (!File.Exists(layoutPath))
                {
                    throw new InvalidOperationException("The Chess editor did not save its project layout.");
                }

                started = process.Start();
                standardError = process.StandardError.ReadToEndAsync();
                standardOutput = process.StandardOutput.ReadToEndAsync();
                timeout.Restart();
                while (!probe.Find(process.Id, expectedTitle))
                {
                    if (process.HasExited || timeout.Elapsed > TimeSpan.FromSeconds(10))
                    {
                        throw new InvalidOperationException("The editor did not reopen the project layout.");
                    }
                    await Task.Delay(50);
                }

                probe.Resize(1100, 700);
                await CaptureFrame("layout-after-restart", frame =>
                    frame.Width == restored.Width && frame.Height == restored.Height &&
                    frame.TryGetSplitters(out var handles) && handles == before &&
                    frame.HasActiveTabAt(before.Left + WindowCapture.SplitterWidth + 20) &&
                    savedFloat.Find(process.Id, "libeEngine - Floating"), requireDefaultWorkspace: false);

                var restoredSize = savedFloat.GetSize();
                var restoredOrigin = savedFloat.GetScreenOrigin();
                timeout.Restart();
                while (restoredSize != savedSize || Math.Abs(restoredOrigin.X - savedOrigin.X) > 2 ||
                    Math.Abs(restoredOrigin.Y - savedOrigin.Y) > 2)
                {
                    if (timeout.Elapsed > TimeSpan.FromSeconds(3))
                    {
                        throw new InvalidOperationException($"Floating window geometry changed after restart: " +
                            $"{savedOrigin} {savedSize} to {restoredOrigin} {restoredSize}.");
                    }
                    await Task.Delay(50);
                    restoredSize = savedFloat.GetSize();
                    restoredOrigin = savedFloat.GetScreenOrigin();
                }

                // A closed secondary window returns its tab to the workspace. Restore the viewport for collapse checks.
                var mainScreenOrigin = probe.GetScreenOrigin();
                var targetX = mainScreenOrigin.X + before.Left + WindowCapture.SplitterWidth + 8 - restoredOrigin.X;
                var targetY = mainScreenOrigin.Y + tabY - restoredOrigin.Y;
                savedFloat.BeginPointerDrag(20, tabY, targetX - 20, targetY - tabY);
                savedFloat.EndPointerDrag(targetX, targetY);
                restored = await CaptureFrame("workspace-after-layout-restart");
            }

            restored.TryGetSplitters(out var restoredSplitters);
            probe.CloseTab(restoredSplitters.Right + 24, tabY);
            await CaptureFrame("default-properties-group-collapsed", frame =>
                !frame.TryGetSplitters(out _) &&
                (project is not null ? frame.GetBrightnessAt(frame.Width - 40, 100) > 280 :
                    frame.GetBrightnessAt(frame.Width - 40, 100) < 20), requireDefaultWorkspace: false);

            probe.CloseTab(20, tabY);
            await CaptureFrame("default-outliner-group-collapsed", frame =>
                !frame.TryGetSplitters(out _) && frame.HasActiveTabAt(20) &&
                (project is not null ? frame.GetBrightnessAt(50, 100) > 280 : frame.GetBrightnessAt(50, 100) < 20),
                requireDefaultWorkspace: false);

            probe.BeginPointerDrag(20, tabY, outsideX - 20, outsideY - tabY);
            probe.EndPointerDrag(outsideX, outsideY);
            using (WindowProbe detachedGame = OperatingSystem.IsWindows() ? new WindowsWindowProbe() : new LinuxWindowProbe())
            {
                await CaptureFrame("last-game-tab-detached", _ => detachedGame.Find(process.Id, "libeEngine - Floating"),
                    requireDefaultWorkspace: false);
                probe.CloseTab(20, tabY);
                var empty = await CaptureFrame("main-layout-empty", frame =>
                    frame.GetBrightnessAt(20, tabY) < 8 && frame.GetBrightnessAt(frame.Width / 2, 100) < 8,
                    requireDefaultWorkspace: false);

                var mainScreen = probe.GetScreenOrigin();
                var floatingScreen = detachedGame.GetScreenOrigin();
                var restoreX = mainScreen.X + empty.Width - 40 - floatingScreen.X;
                var restoreY = mainScreen.Y + empty.Height / 2 - floatingScreen.Y;
                detachedGame.BeginPointerDrag(20, tabY, restoreX - 20, restoreY - tabY);
                detachedGame.EndPointerDrag(restoreX, restoreY);
                await CaptureFrame("main-layout-redocked", frame =>
                    !detachedGame.Find(process.Id, "libeEngine - Floating") && frame.HasActiveTabAt(20) &&
                    (project is not null ? frame.GetBrightnessAt(frame.Width / 2, 100) > 280 :
                        frame.GetBrightnessAt(frame.Width / 2, 100) < 20), requireDefaultWorkspace: false);
            }

            probe.Close();
            using var exitTimeout = new CancellationTokenSource(TimeSpan.FromSeconds(10));
            await process.WaitForExitAsync(exitTimeout.Token);
            if (process.ExitCode != 0)
            {
                throw new InvalidOperationException($"Editor failed on close: {process.ExitCode} {await ReadDiagnostics()}");
            }

            var diagnostics = await ReadDiagnostics();
            if (project is not null && (!diagnostics.Contains("Opened game project '", StringComparison.Ordinal) ||
                !diagnostics.Contains($"({project}).", StringComparison.Ordinal)))
            {
                throw new InvalidOperationException($"Editor did not report opening {project}.\n{diagnostics}");
            }

            if (diagnostics.Contains("Could not save the editor layout", StringComparison.Ordinal) ||
                diagnostics.Contains("Could not restore the editor layout", StringComparison.Ordinal))
            {
                throw new InvalidOperationException($"Editor layout persistence reported an error: {diagnostics}");
            }

            if (diagnostics.Contains("Validation Error", StringComparison.OrdinalIgnoreCase) ||
                diagnostics.Contains("VUID-", StringComparison.Ordinal))
            {
                throw new InvalidOperationException($"Graphics validation reported an error: {diagnostics}");
            }

            if (!string.IsNullOrWhiteSpace(diagnostics))
            {
                Console.Error.WriteLine(diagnostics.TrimEnd());
            }

            Console.WriteLine($"PASS: visible {original.Width}x{original.Height} camera workspace, Scene-only grid, right-button strafe and look, both splitter drags, resize x3, suspend/restore, suspended wait ({idleCpu.TotalMilliseconds:F0}ms CPU), close, exit 0.");
            Console.WriteLine($"Captures: {captures}");
            return 0;
        }
        catch (Exception exception)
        {
            Console.Error.WriteLine(exception.Message);
            return 1;
        }
        finally
        {
            if (started && !process.HasExited)
            {
                process.Kill(entireProcessTree: true);
                await process.WaitForExitAsync();
            }
        }
    }
}

internal abstract class WindowProbe : IDisposable
{
    public abstract bool Find(int processId, string? title = null);
    public abstract (int X, int Y) GetScreenOrigin();
    public abstract string GetTitle();
    public abstract (int Width, int Height) GetSize();
    public abstract void Resize(int width = 960, int height = 600);
    public abstract WindowCapture Capture();
    public abstract bool IsSuspended();
    public abstract void SetSuspended(bool suspended);
    public abstract void Click(int x, int y, bool rightButton = false);
    public abstract void CloseTab(int x, int y);
    public abstract void Look(int x, int y, int deltaY);
    public abstract void SetStrafeRight(int x, int y, bool down);
    public abstract void TypeText(string text);
    public abstract void FinishTextEdit(bool cancel);
    public void DragPointer(int x, int y, int deltaX)
    {
        BeginPointerDrag(x, y, deltaX);
        EndPointerDrag(x + deltaX, y);
    }

    public abstract void BeginPointerDrag(int x, int y, int deltaX, int deltaY = 0);
    public abstract void MovePointerDrag(int x, int y);
    public abstract void EndPointerDrag(int x, int y);
    public abstract void Close();
    public virtual void Dispose()
    {
    }
}
