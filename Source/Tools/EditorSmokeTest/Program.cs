using System.Diagnostics;
using System.Text.Json;

namespace EditorSmokeTest;

internal static class Program
{
    private static async Task<int> Main(string[] args)
    {
        var placementOnly = args.Length == 4 && args[3] == "--placement";
        if (!placementOnly && (args.Length is < 1 or > 3))
        {
            Console.Error.WriteLine("EditorSmokeTest <editor-executable> [capture-directory [game-manifest [--placement]]]");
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
        var project = args.Length >= 3 ? Path.GetFullPath(args[2]) : null;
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
            var expectedTitle = "libeEngine Editor";
            if (project is not null)
            {
                using var definition = JsonDocument.Parse(File.ReadAllText(project));
                expectedTitle = definition.RootElement.GetProperty("name").GetString() + " - Editor";
            }

            while (!probe.Find(process.Id, expectedTitle))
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

            if (placementOnly)
            {
                await VerifyPlacementAsync(process, probe, expectedTitle, project!);
                Console.WriteLine("WINDOW_PLACEMENT_PASS");
                return 0;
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

            var menuBarHeight = 0;
            int WorkspaceTop() => menuBarHeight + WindowCapture.ToolbarHeight;
            void WorkspaceClick(int x, int y) => probe.Click(x, y + WorkspaceTop());
            void WorkspaceCloseTab(int x, int y) => probe.CloseTab(x, y + WorkspaceTop());
            void WorkspaceBeginPointerDrag(int x, int y, int dx, int dy = 0) =>
                probe.BeginPointerDrag(x, y + WorkspaceTop(), dx, dy);
            void WorkspaceMovePointerDrag(int x, int y) => probe.MovePointerDrag(x, y + WorkspaceTop());
            void WorkspaceEndPointerDrag(int x, int y) => probe.EndPointerDrag(x, y + WorkspaceTop());
            void WorkspaceDragPointer(int x, int y, int dx) => probe.DragPointer(x, y + WorkspaceTop(), dx);

            async Task<WindowCapture> CaptureFrame(string name, Func<WindowCapture, bool>? check = null,
                bool sceneView = false, bool hasActiveCamera = true, bool requireDefaultWorkspace = true, bool? isPlaying = null)
            {
                timeout.Restart();
                while (true)
                {
                    if (process.HasExited)
                    {
                        throw new InvalidOperationException($"Editor exited during {name}: {process.ExitCode} {await ReadDiagnostics()}");
                    }

                    var capture = probe.Capture();
                    var workspace = capture.CropToolbar();
                    if (capture.HasPlayToolbar(isPlaying) &&
                        (!requireDefaultWorkspace || workspace.HasCameraWorkspace(project is not null, sceneView, hasActiveCamera)) &&
                        (check is null || check(workspace)))
                    {
                        capture.Save(Path.Combine(captures, name + ".png"));
                        menuBarHeight = capture.MenuBarHeight;
                        return workspace;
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
                frame.HasDefaultPaneWidths() && !frame.HasStaticMeshBox());
            initialFrame.TryGetSplitters(out var initial);

            if (project is not null)
            {
                probe.Click(initialFrame.Width / 2 - 34, menuBarHeight + WindowCapture.ToolbarHeight / 2);
                await CaptureFrame("toolbar-playing", isPlaying: true);
                probe.Click(initialFrame.Width / 2 + 34, menuBarHeight + WindowCapture.ToolbarHeight / 2);
                await CaptureFrame("toolbar-stopped", isPlaying: false);

                // Exercise delivery of native text input and Enter once.
                WorkspaceClick(36, 68);
                WorkspaceClick(initialFrame.Width - 80, 48);
                probe.TypeText("native input smoke");
                probe.FinishTextEdit(cancel: false);
                var renamed = await CaptureFrame("native text input", frame => frame.GetActorNameWidth() > initialFrame.GetActorNameWidth());
                if (probe is WindowsWindowProbe imeProbe)
                {
                    // Keep one check that native IME messages enter the editor's text input path.
                    WorkspaceClick(initialFrame.Width - 80, 48);
                    await CaptureFrame("native IME focus", frame => frame.GetNameCaretX() > 0);
                    imeProbe.CommitImeText("\uD3B8\uC9D1\uD14C\uC2A4\uD2B8\uCE74\uBA54\uB77C");
                    await CaptureFrame("native IME pending", frame =>
                        frame.GetNameCaretX() > 0 && frame.GetActorNameWidth() == renamed.GetActorNameWidth());
                    probe.FinishTextEdit(cancel: false);
                    await CaptureFrame("native IME committed", frame =>
                        frame.GetActorNameWidth() >= 95 && frame.GetActorNameWidth() != renamed.GetActorNameWidth());
                }
            }

            // Outliner and the managed example are tabs in the same group.
            var scriptTabX = 108;
            WorkspaceClick(scriptTabX, 14);
            await CaptureFrame("script-window-open", frame => frame.HasScriptWindowContent(), requireDefaultWorkspace: false);
            // Keep a second tab in Properties while exercising temporary viewport splits.
            const int tabY = 14;
            var propertiesTabX = initial.Right + 28;
            var scriptDestination = initial.Right + 160;
            WorkspaceBeginPointerDrag(scriptTabX, tabY, scriptDestination - scriptTabX);
            WorkspaceEndPointerDrag(scriptDestination, tabY);
            WorkspaceClick(propertiesTabX, tabY);
            await CaptureFrame("script-window-transferred", frame => !frame.HasScriptTabTitle());

            var viewportLeft = initial.Left + WindowCapture.SplitterWidth;
            var outlinerCenterY = initialFrame.Height * 3 / 10;
            WorkspaceBeginPointerDrag(viewportLeft + 20, tabY, 210);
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
            WorkspaceEndPointerDrag(viewportLeft + 230, tabY);
            await CaptureFrame("tab-reorder-cancelled", frame =>
                !frame.HasTabDropMarker(viewportLeft, initial.Right));

            WorkspaceBeginPointerDrag(viewportLeft + 20, tabY, 210);
            WorkspaceEndPointerDrag(viewportLeft + 230, tabY);
            await CaptureFrame("tab-reordered", frame => frame.HasActiveTabAt(viewportLeft + 120) &&
                !frame.HasActiveTabAt(viewportLeft + 8), requireDefaultWorkspace: false);

            WorkspaceBeginPointerDrag(viewportLeft + 120, tabY, 160 - (viewportLeft + 120), outlinerCenterY - tabY);
            await CaptureFrame("tab-transfer-preview", frame => frame.HasTabDropMarker(60, 95),
                requireDefaultWorkspace: false);
            WorkspaceEndPointerDrag(160, outlinerCenterY);
            await CaptureFrame("tab-transferred", frame =>
                frame.HasActiveTabAt(105) && frame.HasActiveTabAt(viewportLeft + 8) &&
                frame.TryGetGroundOrigin(out _) &&
                (project is not null ? frame.GetBrightnessAt(150, 120) > 280 : frame.GetBrightnessAt(150, 120) < 20),
                requireDefaultWorkspace: false);

            WorkspaceBeginPointerDrag(105, tabY, viewportLeft + 8 - 105);
            WorkspaceEndPointerDrag(viewportLeft + 8, tabY);
            await CaptureFrame("tab-transfer-returned", frame => frame.HasActiveTabAt(viewportLeft + 8));

            var viewCenterX = (viewportLeft + initial.Right) / 2;
            var splitDropY = initialFrame.Height - 30;
            WorkspaceBeginPointerDrag(propertiesTabX, tabY, viewCenterX - propertiesTabX, splitDropY - tabY);
            await CaptureFrame("tab-split-preview", frame =>
                frame.GetBrightnessAt(viewportLeft + 30, splitDropY) >
                    initialFrame.GetBrightnessAt(viewportLeft + 30, splitDropY) + 40,
                requireDefaultWorkspace: false);
            WorkspaceEndPointerDrag(viewCenterX, splitDropY);
            var splitTabTop = (initialFrame.Height + WindowCapture.SplitterWidth + 1) / 2;
            await CaptureFrame("tab-split-bottom", frame =>
                frame.HasActiveTabAt(viewportLeft + 20, splitTabTop + 29), requireDefaultWorkspace: false);
            var splitTabY = splitTabTop + tabY;
            WorkspaceBeginPointerDrag(viewportLeft + 20, splitTabY, propertiesTabX - viewportLeft - 20, tabY - splitTabY);
            WorkspaceEndPointerDrag(propertiesTabX, tabY);
            await CaptureFrame("tab-split-collapsed");

            var mainOrigin = probe.GetScreenOrigin();
            const int outsideX = -64;
            const int outsideY = 180;
            WorkspaceBeginPointerDrag(viewportLeft + 20, tabY, outsideX - viewportLeft - 20, outsideY - tabY);
            using (WindowProbe preview = OperatingSystem.IsWindows() ? new WindowsWindowProbe() : new LinuxWindowProbe())
            {
                async Task WaitForPreview(string phase, Func<bool> matches)
                {
                    timeout.Restart();
                    while (!matches())
                    {
                        if (timeout.Elapsed > TimeSpan.FromSeconds(5))
                        {
                            throw new TimeoutException($"The native tab drag preview did not {phase}.");
                        }
                        await Task.Delay(50);
                    }
                }

                const string previewTitle = "Move tab";
                await WaitForPreview("appear outside the editor", () => preview.Find(process.Id, previewTitle));
                var first = preview.GetScreenOrigin();
                WorkspaceMovePointerDrag(outsideX, outsideY + 36);
                await WaitForPreview("follow the pointer", () => preview.Find(process.Id, previewTitle) && preview.GetScreenOrigin().Y != first.Y);
                WorkspaceMovePointerDrag(viewportLeft + 20, tabY);
                await WaitForPreview("hide inside the editor", () => !preview.Find(process.Id, previewTitle));
                WorkspaceMovePointerDrag(outsideX, outsideY);
                await WaitForPreview("reappear outside the editor", () => preview.Find(process.Id, previewTitle));
            }
            WorkspaceEndPointerDrag(outsideX, outsideY);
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
                var dockY = mainOrigin.Y + WorkspaceTop() + tabY - origin.Y;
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
            WorkspaceBeginPointerDrag(gameOnRightX, tabY, viewportLeft + 8 - gameOnRightX);
            WorkspaceEndPointerDrag(viewportLeft + 8, tabY);
            await CaptureFrame("tab-workspace-restored");
            WorkspaceCloseTab(initial.Right + 112, tabY);
            await CaptureFrame("script-window-closed", frame =>
                !frame.HasTabLabel(initial.Right + 96, initial.Right + 146) &&
                frame.HasOutlinerActorAt(0) == (project is not null));

            if (project is not null)
            {
                // Give the persisted layout a nondefault splitter ratio.
                WorkspaceDragPointer(initial.Left + WindowCapture.SplitterWidth / 2, outlinerCenterY, 64);
                await CaptureFrame("left-splitter-dragged", frame =>
                    frame.TryGetSplitters(out var handles) && Math.Abs(handles.Left - initial.Left - 64) <= 1);
            }

            foreach (var size in new[] { (640, 480), (1100, 700) })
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

                await CaptureFrame($"resized-{size.Item1}x{size.Item2}");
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
                WorkspaceBeginPointerDrag(gameTabX, tabY, outsideX - gameTabX, outsideY - tabY);
                WorkspaceEndPointerDrag(outsideX, outsideY);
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
                var targetY = mainScreenOrigin.Y + WorkspaceTop() + tabY - restoredOrigin.Y;
                savedFloat.BeginPointerDrag(20, tabY, targetX - 20, targetY - tabY);
                savedFloat.EndPointerDrag(targetX, targetY);
                restored = await CaptureFrame("workspace-after-layout-restart");
            }

            // Close the Project tab before exercising the empty main workspace.
            var projectTabY = (int)MathF.Round((restored.Height - WindowCapture.SplitterWidth) * 0.6f) +
                WindowCapture.SplitterWidth + tabY;
            WorkspaceCloseTab(20, projectTabY);
            restored.TryGetSplitters(out var restoredSplitters);
            WorkspaceCloseTab(restoredSplitters.Right + 24, tabY);
            await CaptureFrame("default-properties-group-collapsed", frame =>
                !frame.TryGetSplitters(out _) &&
                (project is not null ? frame.GetBrightnessAt(frame.Width - 40, 100) > 280 :
                    frame.GetBrightnessAt(frame.Width - 40, 100) < 20), requireDefaultWorkspace: false);

            WorkspaceCloseTab(20, tabY);
            await CaptureFrame("default-outliner-group-collapsed", frame =>
                !frame.TryGetSplitters(out _) && frame.HasActiveTabAt(20) &&
                (project is not null ? frame.GetBrightnessAt(50, 100) > 280 : frame.GetBrightnessAt(50, 100) < 20),
                requireDefaultWorkspace: false);

            WorkspaceBeginPointerDrag(20, tabY, outsideX - 20, outsideY - tabY);
            WorkspaceEndPointerDrag(outsideX, outsideY);
            using (WindowProbe detachedGame = OperatingSystem.IsWindows() ? new WindowsWindowProbe() : new LinuxWindowProbe())
            {
                await CaptureFrame("last-game-tab-detached", _ => detachedGame.Find(process.Id, "libeEngine - Floating"),
                    requireDefaultWorkspace: false);
                WorkspaceCloseTab(20, tabY);
                var empty = await CaptureFrame("main-layout-empty", frame =>
                    frame.GetBrightnessAt(20, tabY) < 8 && frame.GetBrightnessAt(frame.Width / 2, 100) < 8,
                    requireDefaultWorkspace: false);

                var mainScreen = probe.GetScreenOrigin();
                var floatingScreen = detachedGame.GetScreenOrigin();
                var restoreX = mainScreen.X + empty.Width - 40 - floatingScreen.X;
                var restoreY = mainScreen.Y + WorkspaceTop() + empty.Height / 2 - floatingScreen.Y;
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

            var projectChecks = project is null ? "" : ", native text entry and layout restart";
            Console.WriteLine($"PASS: visible {original.Width}x{original.Height} workspace, docking, splitter drags, resize, " +
                $"suspend/restore ({idleCpu.TotalMilliseconds:F0}ms suspended CPU), clean exit{projectChecks}.");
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

    private static async Task VerifyPlacementAsync(Process process, WindowProbe probe, string title, string project)
    {
        static async Task WaitForAsync(Func<bool> condition, string failure)
        {
            var timeout = Stopwatch.StartNew();
            while (!condition())
            {
                if (timeout.Elapsed > TimeSpan.FromSeconds(10))
                {
                    throw new TimeoutException(failure);
                }
                await Task.Delay(50);
            }
        }

        async Task CloseAsync()
        {
            probe.Close();
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(10));
            await process.WaitForExitAsync(timeout.Token);
            if (process.ExitCode != 0)
            {
                throw new InvalidOperationException($"Editor exited with {process.ExitCode} while saving placement.");
            }
        }

        async Task ReopenAsync()
        {
            process.Start();
            _ = process.StandardError.ReadToEndAsync();
            _ = process.StandardOutput.ReadToEndAsync();
            await WaitForAsync(() => probe.Find(process.Id, title) && probe.GetSize().Width > 0 && HasDisplayPosition(),
                "The editor did not reopen the project layout.");
        }

        bool HasDisplayPosition()
        {
            var position = probe.GetScreenOrigin();
            return Math.Abs(position.X) <= 16000 && Math.Abs(position.Y) <= 16000;
        }

        await WaitForAsync(HasDisplayPosition, "The window manager did not place the editor on a display.");
        var windows = probe as WindowsWindowProbe;
        var movedDisplays = windows?.MoveToAnotherDisplay() == true;
        var display = windows?.GetDisplay();
        var initialSize = probe.GetSize();
        probe.Resize(840, 560);
        await WaitForAsync(() => probe.GetSize() != initialSize && HasDisplayPosition(),
            "The editor did not resize before saving.");
        // Let XWayland finish mapping and the editor consume the normal resize before requesting maximize.
        if (OperatingSystem.IsLinux())
        {
            await Task.Delay(300);
        }
        var normalSize = probe.GetSize();
        var normalOrigin = probe.GetScreenOrigin();
        bool HasNormalPlacement() => probe.GetSize() == normalSize &&
            Math.Abs(probe.GetScreenOrigin().X - normalOrigin.X) <= 2 &&
            Math.Abs(probe.GetScreenOrigin().Y - normalOrigin.Y) <= 2;

        var canMaximize = probe.SupportsMaximizing();
        if (canMaximize)
        {
            probe.SetMaximized(true);
            await WaitForAsync(() => probe.IsMaximized() && probe.GetSize() != normalSize,
                "The window manager did not maximize the editor.");
        }
        await CloseAsync();
        await ReopenAsync();
        if (canMaximize)
        {
            await WaitForAsync(() => probe.IsMaximized() && probe.GetSize() != normalSize,
                "The editor did not reopen maximized.");
        }
        if (windows?.GetDisplay() != display)
        {
            throw new InvalidOperationException("The editor reopened on a different display.");
        }
        if (canMaximize)
        {
            probe.SetMaximized(false);
        }
        try
        {
            await WaitForAsync(HasNormalPlacement, "The editor did not restore the normal size and position.");
        }
        catch (TimeoutException error)
        {
            throw new InvalidOperationException($"{error.Message} Expected {normalOrigin} {normalSize}, " +
                $"got {probe.GetScreenOrigin()} {probe.GetSize()}.", error);
        }
        await CloseAsync();

        var platform = OperatingSystem.IsWindows() ? "Windows" : "Linux";
        var path = Path.Combine(Path.GetDirectoryName(project)!, "Artifacts", "Editor",
            $"{Path.GetFileNameWithoutExtension(project)}.{platform}.layout");
        var lines = File.ReadAllLines(path);
        if (lines.Length < 4 || !lines[0].StartsWith("libe-dock-layout-3 ", StringComparison.Ordinal) || lines[1] != "1")
        {
            throw new InvalidOperationException("The layout did not contain a saved main window placement.");
        }
        // Emulate the saved display being disconnected without changing the machine's desktop.
        lines[2] = "-90000 -90000 840 560 0 1 -89580 -89720";
        File.WriteAllLines(path, lines);
        await ReopenAsync();
        await CloseAsync();
        Console.WriteLine($"Maximize checked: {canMaximize}. Moved to another display: {movedDisplays}.");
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
    public abstract bool SupportsMaximizing();
    public abstract bool IsMaximized();
    public abstract void SetMaximized(bool maximized);
    public abstract void Click(int x, int y, bool rightButton = false);
    public abstract void CloseTab(int x, int y);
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
