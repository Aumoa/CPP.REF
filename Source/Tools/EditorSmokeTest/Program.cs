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

            async Task<WindowCapture> WaitForFrame(string name, Func<WindowCapture, bool> observed)
            {
                timeout.Restart();
                while (true)
                {
                    if (process.HasExited)
                    {
                        throw new InvalidOperationException($"Editor exited during {name}: {process.ExitCode} {await ReadDiagnostics()}");
                    }

                    var frame = probe.Capture();
                    if (observed(frame))
                    {
                        return frame;
                    }

                    if (timeout.Elapsed > TimeSpan.FromSeconds(10))
                    {
                        frame.Save(Path.Combine(captures, name + "-failed.png"));
                        throw new TimeoutException($"Expected native window output was not visible during {name}.");
                    }

                    await Task.Delay(100);
                }
            }

            var initial = await WaitForFrame("initial presentation", frame => frame.IsViewTabSelected(sceneView: false));
            if (project is not null)
            {
                // Exercise delivery of native text input and Enter once.
                probe.Click(36, 46);
                probe.Click(initial.Width - 80, 48);
                probe.TypeText("native input smoke");
                probe.CommitTextEdit();
                var renamed = await WaitForFrame("native text input", frame => frame.GetActorNameWidth() > initial.GetActorNameWidth());
                if (probe is WindowsWindowProbe windows)
                {
                    // Keep one check that native IME messages enter the editor's text input path.
                    probe.Click(initial.Width - 80, 48);
                    await WaitForFrame("native IME focus", frame => frame.GetNameCaretX() > 0);
                    windows.CommitImeText("\uD3B8\uC9D1\uD14C\uC2A4\uD2B8\uCE74\uBA54\uB77C");
                    await WaitForFrame("native IME pending", frame =>
                        frame.GetNameCaretX() > 0 && frame.GetActorNameWidth() == renamed.GetActorNameWidth());
                    probe.CommitTextEdit();
                    await WaitForFrame("native IME committed", frame =>
                        frame.GetActorNameWidth() >= 95 && frame.GetActorNameWidth() != renamed.GetActorNameWidth());
                }
            }

            if (!initial.TryGetSplitters(out var handles))
            {
                throw new InvalidOperationException("Cannot locate the viewport for the native click.");
            }
            probe.Click(handles.Left + 8 + 115, 14);
            await WaitForFrame("native click", frame => frame.IsViewTabSelected(sceneView: true));

            // One reconfiguration is enough to exercise the native drawable resize path.
            var requestedWidth = original.Width == 960 ? 900 : 960;
            probe.Resize(requestedWidth, 600);
            var resized = await WaitForFrame("native resize", frame =>
                frame.Width != original.Width && frame.IsViewTabSelected(sceneView: true));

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

            await WaitForFrame("native restore", frame =>
                frame.Width == resized.Width && frame.Height == resized.Height && frame.IsViewTabSelected(sceneView: true));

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
                diagnostics.Contains("VUID-", StringComparison.Ordinal) ||
                diagnostics.Contains("SYNC-HAZARD", StringComparison.Ordinal))
            {
                throw new InvalidOperationException($"Graphics validation reported an error: {diagnostics}");
            }

            if (!string.IsNullOrWhiteSpace(diagnostics))
            {
                Console.Error.WriteLine(diagnostics.TrimEnd());
            }

            Console.WriteLine($"PASS: visible {original.Width}x{original.Height}, native input, resize, suspend/restore, suspended wait ({idleCpu.TotalMilliseconds:F0}ms CPU), close, exit 0.");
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
    public abstract void Click(int x, int y);
    public abstract void TypeText(string text);
    public abstract void CommitTextEdit();
    public abstract void Close();
    public virtual void Dispose()
    {
    }
}
