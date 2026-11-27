using System.Diagnostics;

namespace EditorSmokeTest;

internal static class Program
{
    private static async Task<int> Main(string[] args)
    {
        if (args.Length is < 1 or > 2)
        {
            Console.Error.WriteLine("EditorSmokeTest <editor-executable> [capture-directory]");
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

            var original = probe.GetSize();
            if (original.Width <= 0 || original.Height <= 0)
            {
                throw new InvalidOperationException("The window has no visible client area.");
            }

            var root = new DirectoryInfo(Path.GetDirectoryName(Path.GetFullPath(args[0]))!);
            while (root.Parent is not null && !File.Exists(Path.Combine(root.FullName, "libe.project.json")))
            {
                root = root.Parent;
            }

            if (args.Length == 1 && !File.Exists(Path.Combine(root.FullName, "libe.project.json")))
            {
                throw new InvalidOperationException("Specify a capture directory when the editor is outside a libe project.");
            }

            var captures = args.Length == 2 ? Path.GetFullPath(args[1])
                : Path.Combine(root.FullName, "Artifacts", "Tests", "EditorSmokeTest", OperatingSystem.IsWindows() ? "Windows" : "Linux");
            async Task<WindowCapture> CaptureFrame(string name, Func<WindowCapture, bool>? check = null)
            {
                timeout.Restart();
                while (true)
                {
                    if (process.HasExited)
                    {
                        throw new InvalidOperationException($"Editor exited during {name}: {process.ExitCode} {await ReadDiagnostics()}");
                    }

                    var capture = probe.Capture();
                    if (capture.HasExpectedFrame() && (check is null || check(capture)))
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

            var initialFrame = await CaptureFrame("initial");
            initialFrame.TryGetSplitters(out var initial);
            probe.DragSplitter(initial.Left + 4, initialFrame.Height / 2, 64);
            var leftFrame = await CaptureFrame("left-splitter-dragged", frame =>
                frame.TryGetSplitters(out var handles) && Math.Abs(handles.Left - initial.Left - 64) <= 1);
            leftFrame.TryGetSplitters(out var leftDragged);
            probe.DragSplitter(leftDragged.Right + 4, leftFrame.Height / 2, -52);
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
            if (diagnostics.Contains("Validation Error", StringComparison.OrdinalIgnoreCase) ||
                diagnostics.Contains("VUID-", StringComparison.Ordinal))
            {
                throw new InvalidOperationException($"Graphics validation reported an error: {diagnostics}");
            }

            if (!string.IsNullOrWhiteSpace(diagnostics))
            {
                Console.Error.WriteLine(diagnostics.TrimEnd());
            }

            Console.WriteLine($"PASS: visible {original.Width}x{original.Height} editor layout, both splitter drags, viewport triangle and FPS, resize x3, suspend/restore, camera movement, suspended wait ({idleCpu.TotalMilliseconds:F0}ms CPU), close, exit 0.");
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
    public abstract (int Width, int Height) GetSize();
    public abstract void Resize(int width = 960, int height = 600);
    public abstract WindowCapture Capture();
    public abstract bool IsSuspended();
    public abstract void SetSuspended(bool suspended);
    public abstract void SetMovementKey(bool down);
    public abstract void DragSplitter(int x, int y, int deltaX);
    public abstract void Close();
    public virtual void Dispose()
    {
    }
}
