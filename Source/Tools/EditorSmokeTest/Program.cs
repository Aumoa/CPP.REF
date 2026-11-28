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
                double triangleX = 0.1, double rotationDegrees = 0, double scaleX = 0.8, double cameraX = 0.2)
            {
                timeout.Restart();
                while (true)
                {
                    if (process.HasExited)
                    {
                        throw new InvalidOperationException($"Editor exited during {name}: {process.ExitCode} {await ReadDiagnostics()}");
                    }

                    var capture = probe.Capture();
                    if (capture.HasExpectedFrame(triangleX, rotationDegrees, scaleX, cameraX) &&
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

            var initialFrame = await CaptureFrame("initial", frame => frame.HasDefaultPaneWidths());
            initialFrame.TryGetSplitters(out var initial);
            probe.Click(24, 46);
            var actorFrame = await CaptureFrame("actor-selected", frame => frame.HasActorProperties());
            void ClickField(WindowCapture frame, int row, int column)
            {
                var (x, y) = frame.GetPropertyFieldPoint(row, column);
                probe.Click(x, y);
            }
            probe.Click(24, 14);
            ClickField(actorFrame, 0, 0);
            probe.TypeNumber("0.5");
            await CaptureFrame("actor-position-preview", frame => frame.HasActorProperties(editing: (0, 0)), triangleX: 0.5);
            probe.FinishPropertyEdit(cancel: true);
            await CaptureFrame("actor-position-canceled", frame => frame.HasActorProperties());

            var positionLabel = actorFrame.GetPropertyFieldPoint(0, 0, label: true);
            probe.DragPointer(positionLabel.X, positionLabel.Y, 40);
            await CaptureFrame("actor-position-applied", frame => frame.HasActorProperties(), triangleX: 0.5);
            ClickField(actorFrame, 0, 0);
            probe.TypeNumber("0.1");
            probe.FinishPropertyEdit(cancel: false);
            await CaptureFrame("actor-position-restored", frame => frame.HasActorProperties());

            var rotationLabel = actorFrame.GetPropertyFieldPoint(1, 2, label: true);
            probe.BeginPointerDrag(rotationLabel.X, rotationLabel.Y, 25);
            await CaptureFrame("actor-rotation-preview", frame => frame.HasActorProperties(editing: (1, 2)),
                rotationDegrees: 25);
            probe.FinishPropertyEdit(cancel: true);
            probe.EndPointerDrag(rotationLabel.X + 25, rotationLabel.Y);
            await CaptureFrame("actor-rotation-canceled", frame => frame.HasActorProperties());

            ClickField(actorFrame, 2, 0);
            probe.TypeNumber("0.45");
            await CaptureFrame("actor-scale-preview", frame => frame.HasActorProperties(editing: (2, 0)), scaleX: 0.45);
            probe.FinishPropertyEdit(cancel: false);
            await CaptureFrame("actor-scale-applied", frame => frame.HasActorProperties(), scaleX: 0.45);
            ClickField(actorFrame, 2, 0);
            probe.TypeNumber("0.8");
            probe.FinishPropertyEdit(cancel: false);
            await CaptureFrame("actor-scale-restored", frame => frame.HasActorProperties());

            probe.Click(24, 68);
            // The managed drawer puts Rotation first, so Position X is on the second row.
            ClickField(actorFrame, 1, 0);
            probe.TypeNumber("-0.2");
            await CaptureFrame("camera-managed-drawer-preview",
                frame => frame.HasActorProperties(editing: (1, 0), cameraSelected: true), cameraX: -0.2);
            probe.FinishPropertyEdit(cancel: true);
            await CaptureFrame("camera-managed-drawer-canceled",
                frame => frame.HasActorProperties(cameraSelected: true));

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

                var resized = await CaptureFrame($"resized-{size.Item1}x{size.Item2}",
                    frame => frame.HasActorProperties(cameraSelected: true));
                if (size.Item1 == 640)
                {
                    if (!resized.TryGetSplitters(out var handles) || resized.Width - handles.Right - 8 < 216)
                    {
                        throw new InvalidOperationException("The Properties pane shrank below its configured minimum.");
                    }
                    ClickField(resized, 1, 0);
                    probe.TypeNumber("0");
                    await CaptureFrame("camera-narrow-inspector-preview",
                        frame => frame.HasActorProperties(editing: (1, 0), cameraSelected: true), cameraX: 0);
                    probe.FinishPropertyEdit(cancel: true);
                    await CaptureFrame("camera-narrow-inspector-canceled",
                        frame => frame.HasActorProperties(cameraSelected: true));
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

            var beforeMovement = probe.Capture();
            probe.SetMovementKey(true);
            await Task.Delay(350);
            probe.SetMovementKey(false);
            await Task.Delay(300);
            var afterMovement = probe.Capture();
            if (beforeMovement.Width != afterMovement.Width || beforeMovement.Height != afterMovement.Height ||
                beforeMovement.Pixels.Zip(afterMovement.Pixels).Count(pair => Math.Abs(pair.First - pair.Second) > 20) < 3000)
            {
                throw new InvalidOperationException("Camera movement did not visibly change the presented frame.");
            }

            afterMovement.Save(Path.Combine(captures, "camera-moved.png"));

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

            Console.WriteLine($"PASS: visible {original.Width}x{original.Height} dock tabs, Actor selection and Transform edits, both splitter drags, viewport triangle and FPS, resize x3, suspend/restore, camera movement, suspended wait ({idleCpu.TotalMilliseconds:F0}ms CPU), close, exit 0.");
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
    public abstract bool Find(int processId);
    public abstract string GetTitle();
    public abstract (int Width, int Height) GetSize();
    public abstract void Resize(int width = 960, int height = 600);
    public abstract WindowCapture Capture();
    public abstract bool IsSuspended();
    public abstract void SetSuspended(bool suspended);
    public abstract void SetMovementKey(bool down);
    public abstract void Click(int x, int y);
    public abstract void TypeNumber(string text);
    public abstract void FinishPropertyEdit(bool cancel);
    public void DragPointer(int x, int y, int deltaX)
    {
        BeginPointerDrag(x, y, deltaX);
        EndPointerDrag(x + deltaX, y);
    }

    public abstract void BeginPointerDrag(int x, int y, int deltaX);
    public abstract void EndPointerDrag(int x, int y);
    public abstract void Close();
    public virtual void Dispose()
    {
    }
}
