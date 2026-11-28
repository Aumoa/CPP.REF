using System.Diagnostics;
using System.Text.Json;

namespace EditorSmokeTest;

internal static class Program
{
    private static async Task<int> Main(string[] args)
    {
        var editingOnly = args.Length == 4 && args[3] == "--editing-only";
        if (!editingOnly && args.Length is < 1 or > 3)
        {
            Console.Error.WriteLine("EditorSmokeTest <editor-executable> [capture-directory [game-manifest [--editing-only]]]");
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
            process.StartInfo.ArgumentList.Add("--project");
            process.StartInfo.ArgumentList.Add(project);
        }

        var started = false;
        try
        {
            started = process.Start();
            var standardError = process.StandardError.ReadToEndAsync();
            var standardOutput = process.StandardOutput.ReadToEndAsync();
            async Task<string> ReadDiagnostics() => (await standardError) + (await standardOutput);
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
                bool sceneView = false, bool hasActiveCamera = true)
            {
                timeout.Restart();
                while (true)
                {
                    if (process.HasExited)
                    {
                        throw new InvalidOperationException($"Editor exited during {name}: {process.ExitCode} {await ReadDiagnostics()}");
                    }

                    var capture = probe.Capture();
                    if (capture.HasCameraWorkspace(project is not null, sceneView, hasActiveCamera) &&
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
            async Task CheckEditing()
            {
                var nameWidth = initialFrame.GetActorNameWidth();
                var fieldX = initialFrame.Width - 80;
                var checkboxX = initial.Right + 8 + 20;
                probe.Click(36, 46);
                probe.PressKey(EditKey.Rename);
                probe.TypeText("inspection camera");
                probe.FinishTextEdit(cancel: false);
                var renamed = await CaptureFrame("actor-renamed", frame =>
                    frame.HasActorInspector(isActive: true) && frame.GetActorNameWidth() > nameWidth + 15);

                probe.Click(fieldX, 48);
                var nameCaret = await CaptureFrame("name-caret-on-click", frame => frame.GetNameCaretX() > 0);
                probe.Click(initial.Right + 45, 48);
                await CaptureFrame("name-caret-moved", frame =>
                    frame.GetNameCaretX() > 0 && frame.GetNameCaretX() < nameCaret.GetNameCaretX());
                probe.TypeText("x");
                probe.FinishTextEdit(cancel: true);
                probe.Click(checkboxX, 53);
                await CaptureFrame("actor-inactive",
                    frame => frame.HasActorInspector(isActive: false) && frame.GetActorNameWidth() == renamed.GetActorNameWidth(),
                    hasActiveCamera: false);
                probe.Click(checkboxX, 53);
                await CaptureFrame("actor-active", frame => frame.HasActorInspector(isActive: true));

                if (probe is WindowsWindowProbe windowsProbe)
                {
                    probe.Click(36, 46);
                    probe.PressKey(EditKey.Rename);
                    await CaptureFrame("ime-edit-focused", frame => frame.GetNameCaretX() > 0);
                    windowsProbe.CommitImeText("편집테스트카메라");
                    await CaptureFrame("ime-result-pending", frame =>
                        frame.GetNameCaretX() > 0 && frame.GetActorNameWidth() == renamed.GetActorNameWidth());
                    probe.FinishTextEdit(cancel: false);
                    await CaptureFrame("ime-result-committed", frame =>
                        frame.GetActorNameWidth() >= 95 && frame.GetActorNameWidth() != renamed.GetActorNameWidth());
                }

                probe.Click(36, 70);
                probe.Click(initialFrame.Width - 155, 114);
                var vectorX = await CaptureFrame("vector-x-edit", frame => frame.GetFocusedVectorFieldStart() > 0);
                probe.TypeText("9");
                probe.PressKey(EditKey.Tab);
                var vectorY = await CaptureFrame("vector-y-edit", frame =>
                    frame.GetFocusedVectorFieldStart() > vectorX.GetFocusedVectorFieldStart());
                probe.PressKey(EditKey.Tab);
                await CaptureFrame("vector-z-edit", frame =>
                    frame.GetFocusedVectorFieldStart() > vectorY.GetFocusedVectorFieldStart());
                probe.PressKey(EditKey.Tab, shift: true);
                await CaptureFrame("vector-shift-tab", frame =>
                    frame.GetFocusedVectorFieldStart() == vectorY.GetFocusedVectorFieldStart());
                probe.FinishTextEdit(cancel: true);
                probe.Click(initialFrame.Width - 155, 114);
                probe.TypeText("1");
                probe.FinishTextEdit(cancel: false);

                probe.Click(36, 70);
                probe.Click(checkboxX, 53);
                await CaptureFrame("box-inactive", frame => frame.HasActorInspector(isActive: false) && !frame.HasStaticMeshBox());
                probe.Click(checkboxX, 53);
                await CaptureFrame("box-active", frame => frame.HasActorInspector(isActive: true) && frame.HasStaticMeshBox());

                probe.Click(24, 46, rightButton: true);
                await CaptureFrame("outliner-menu", frame => frame.HasOutlinerMenuAt(24, 46));
                probe.Click(24, 70, rightButton: true);
                await CaptureFrame("outliner-menu-retargeted", frame =>
                    frame.HasOutlinerMenuAt(24, 70) && !frame.HasOutlinerMenuAt(24, 46));
                probe.FinishTextEdit(cancel: true);
                probe.PressKey(EditKey.Delete);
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

            async Task FinishProbe()
            {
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

                if (diagnostics.Contains("Validation Error", StringComparison.OrdinalIgnoreCase) ||
                    diagnostics.Contains("VUID-", StringComparison.Ordinal))
                {
                    throw new InvalidOperationException($"Graphics validation reported an error: {diagnostics}");
                }

                if (!string.IsNullOrWhiteSpace(diagnostics))
                {
                    Console.Error.WriteLine(diagnostics.TrimEnd());
                }

            }

            if (editingOnly)
            {
                await CheckEditing();
                await FinishProbe();
                Console.WriteLine($"PASS: editor field navigation, renaming, context-menu switching and deletion. Captures: {captures}");
                return 0;
            }

            probe.Click(initial.Left + 8 + 115, 14);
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
                await CheckEditing();
            }

            probe.DragPointer(initial.Left + 4, initialFrame.Height / 2, 64);
            var leftFrame = await CaptureFrame("left-splitter-dragged", frame =>
                frame.TryGetSplitters(out var handles) && Math.Abs(handles.Left - initial.Left - 64) <= 1);
            leftFrame.TryGetSplitters(out var leftDragged);
            probe.DragPointer(leftDragged.Right + 4, leftFrame.Height / 2, -52);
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
                    if (!resized.TryGetSplitters(out var handles) || resized.Width - handles.Right - 8 < 216)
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

            await CaptureFrame("restored");

            await FinishProbe();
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

internal enum EditKey
{
    Tab,
    Rename,
    Delete,
}

internal abstract class WindowProbe : IDisposable
{
    public abstract bool Find(int processId);
    public abstract string GetTitle();
    public abstract (int Width, int Height) GetSize();
    public abstract void Resize(int width = 960, int height = 600);
    public abstract WindowCapture Capture();
    public abstract bool IsSuspended();
    public abstract void SetSuspended(bool suspended);
    public abstract void Click(int x, int y, bool rightButton = false);
    public abstract void Look(int x, int y, int deltaY);
    public abstract void SetStrafeRight(int x, int y, bool down);
    public abstract void TypeText(string text);
    public abstract void FinishTextEdit(bool cancel);
    public abstract void PressKey(EditKey key, bool shift = false);
    public void DragPointer(int x, int y, int deltaX)
    {
        BeginPointerDrag(x, y, deltaX);
        EndPointerDrag(x + deltaX, y);
    }

    public abstract void BeginPointerDrag(int x, int y, int deltaX, int deltaY = 0);
    public abstract void EndPointerDrag(int x, int y);
    public abstract void Close();
    public virtual void Dispose()
    {
    }
}
