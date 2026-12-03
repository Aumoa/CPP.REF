using System.Diagnostics;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Text;

namespace libe;

internal sealed class PlayerBuildService(EditorStartup.EditorProject project) : EditorBuildService
{
    private Task<PackageBuildState>? m_build;
    private CancellationTokenSource? m_cancellation;
    private volatile PackageBuildStage m_stage;

    public override bool StartPackage(EditorText output, bool run)
    {
        if (m_build is { IsCompleted: false })
        {
            return false;
        }

        // The callback argument points into native storage and is valid only during this call.
        var destination = output.CopyText();
        m_cancellation?.Dispose();
        m_cancellation = new CancellationTokenSource();
        var token = m_cancellation.Token;
        m_stage = PackageBuildStage.StartBuildTool;
        m_build = Task.Run(() => PackageAsync(destination, run, token));
        return true;
    }

    public override PackageBuildState GetBuildState() => m_build switch
    {
        null => PackageBuildState.Idle,
        { IsCompletedSuccessfully: true } build => build.Result,
        { IsCompleted: true } => PackageBuildState.Failed,
        _ when m_cancellation!.IsCancellationRequested => PackageBuildState.Cancelling,
        _ => PackageBuildState.Running,
    };

    public override PackageBuildStage GetBuildStage() => m_stage;

    public override void CancelPackage()
    {
        if (m_build is { IsCompleted: false })
        {
            m_cancellation!.Cancel();
        }
    }

    private async Task<PackageBuildState> PackageAsync(string destination, bool run, CancellationToken cancellationToken)
    {
        var log = Path.Combine(project.Root, "Artifacts", "Editor", "PlayerBuild.log");
        try
        {
            Directory.CreateDirectory(Path.GetDirectoryName(log)!);
            using var writer = new StreamWriter(log)
            {
                AutoFlush = true,
            };
            var logWriter = TextWriter.Synchronized(writer);
            logWriter.WriteLine($"Packaging {project.Name} into {destination}.");
            var engine = typeof(EditorStartup).Assembly.GetCustomAttributes<AssemblyMetadataAttribute>()
                .SingleOrDefault(attribute => attribute.Key == "libe.EngineRoot")?.Value;
            if (engine is null)
            {
                throw new InvalidOperationException("The editor build does not identify its source engine.");
            }
            var tool = Path.Combine(engine, "Source", "Tools", "BuildTool", "BuildTool.csproj");
            if (!File.Exists(tool))
            {
                throw new FileNotFoundException("Could not locate the BuildTool project.", tool);
            }

            var dotnetName = OperatingSystem.IsWindows() ? "dotnet.exe" : "dotnet";
            var dotnet = Path.GetFullPath(Path.Combine(RuntimeEnvironment.GetRuntimeDirectory(), "..", "..", "..", dotnetName));
            var build = new ProcessStartInfo(File.Exists(dotnet) ? dotnet : dotnetName)
            {
                WorkingDirectory = project.Root,
                UseShellExecute = false,
                CreateNoWindow = true,
                RedirectStandardInput = true,
                RedirectStandardOutput = true,
                RedirectStandardError = true,
                StandardOutputEncoding = Encoding.UTF8,
                StandardErrorEncoding = Encoding.UTF8,
            };
            string[] arguments =
            [
                "run", "--project", tool, "--no-launch-profile", "--", "package",
                "--project", project.ManifestPath, "--engine", engine, "--output", destination, "--editor-progress", "true",
            ];
            foreach (var argument in arguments)
            {
                build.ArgumentList.Add(argument);
            }

            cancellationToken.ThrowIfCancellationRequested();
            using var process = Process.Start(build) ?? throw new InvalidOperationException("Could not start BuildTool.");
            const string stagePrefix = "Package stage: ";
            const string executablePrefix = "Package executable: ";
            string? executable = null;
            var stdout = DrainAsync(process.StandardOutput, logWriter, line =>
            {
                if (line.StartsWith(stagePrefix, StringComparison.Ordinal) &&
                    Enum.TryParse<PackageBuildStage>(line.AsSpan(stagePrefix.Length), out var stage))
                {
                    m_stage = stage;
                }
                if (line.StartsWith(executablePrefix, StringComparison.Ordinal))
                {
                    executable = line[executablePrefix.Length..];
                }
            });
            var stderr = DrainAsync(process.StandardError, logWriter);
            using (cancellationToken.Register(() =>
            {
                try
                {
                    process.StandardInput.Close();
                }
                catch (IOException)
                {
                    // BuildTool may already have exited.
                }
            }))
            {
                await process.WaitForExitAsync();
                await Task.WhenAll(stdout, stderr);
            }
            if (process.ExitCode == 130 && cancellationToken.IsCancellationRequested)
            {
                return PackageBuildState.Cancelled;
            }
            if (process.ExitCode != 0)
            {
                Console.Error.WriteLine($"BuildTool exited with code {process.ExitCode}. See {log}");
                return PackageBuildState.Failed;
            }
            if (!run || cancellationToken.IsCancellationRequested)
            {
                return PackageBuildState.Succeeded;
            }

            try
            {
                m_stage = PackageBuildStage.LaunchPlayer;
                if (executable is null)
                {
                    throw new InvalidDataException("BuildTool did not report the packaged executable.");
                }
                var relative = Path.GetRelativePath(destination, executable);
                if (Path.IsPathRooted(relative) || relative == ".." ||
                    relative.StartsWith(".." + Path.DirectorySeparatorChar, StringComparison.Ordinal))
                {
                    throw new InvalidDataException("BuildTool reported an executable outside the selected output folder.");
                }
                if (cancellationToken.IsCancellationRequested)
                {
                    return PackageBuildState.Succeeded;
                }
                using var game = Process.Start(new ProcessStartInfo(executable)
                {
                    WorkingDirectory = Path.GetDirectoryName(executable)!,
                    UseShellExecute = false,
                }) ?? throw new InvalidOperationException("Could not start the packaged game.");
                return PackageBuildState.Launched;
            }
            catch (Exception error)
            {
                logWriter.WriteLine(error);
                Console.Error.WriteLine(error);
                return PackageBuildState.LaunchFailed;
            }
        }
        catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
        {
            return PackageBuildState.Cancelled;
        }
        catch (Exception error)
        {
            Console.Error.WriteLine(error);
            if (File.Exists(log))
            {
                await File.AppendAllTextAsync(log, error + Environment.NewLine);
            }
            return PackageBuildState.Failed;
        }
    }

    private static async Task DrainAsync(StreamReader reader, TextWriter log, Action<string>? onLine = null)
    {
        IOException? logFailure = null;
        while (await reader.ReadLineAsync() is { } line)
        {
            onLine?.Invoke(line);
            if (logFailure is null)
            {
                try
                {
                    log.WriteLine(line);
                }
                catch (IOException error)
                {
                    // Keep consuming the pipe so BuildTool can finish even if the log stops accepting writes.
                    logFailure = error;
                }
            }
        }
        if (logFailure is not null)
        {
            throw logFailure;
        }
    }
}
