using System.Diagnostics;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Text;

namespace libe;

internal sealed class PlayerBuildService : EditorBuildService
{
    private readonly EditorStartup.EditorProject m_project;
    private Task<PackageBuildState>? m_build;
    private CancellationTokenSource? m_cancellation;
    private volatile PackageBuildStage m_stage;

    public unsafe PlayerBuildService(EditorStartup.EditorProject project)
    {
        m_project = project;
        if (project.PlayerTarget is { Length: > 0 } target)
        {
            fixed (char* data = target)
            {
                SetPackageTarget(new EditorText(data, target.Length));
            }
        }
    }

    public override bool StartRefresh() => StartBuild(null, PackagePlatform.Desktop, false);

    public override bool StartPackage(EditorText output, PackagePlatform platform, bool run)
    {
        if (run && platform != PackagePlatform.Desktop)
        {
            return false;
        }

        // Copy native storage before leaving the callback.
        return StartBuild(output.CopyText(), platform, run);
    }

    private bool StartBuild(string? destination, PackagePlatform platform, bool run)
    {
        if (m_build is { IsCompleted: false })
        {
            return false;
        }

        m_cancellation?.Dispose();
        m_cancellation = new CancellationTokenSource();
        var token = m_cancellation.Token;
        m_stage = PackageBuildStage.StartBuildTool;
        m_build = Task.Run(() => BuildAsync(destination, platform, run, token));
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

    private async Task<PackageBuildState> BuildAsync(string? destination, PackagePlatform platform, bool run,
        CancellationToken cancellationToken)
    {
        var log = Path.Combine(m_project.Root, "Artifacts", "Editor", destination is null ? "Refresh.log" : "PlayerBuild.log");
        try
        {
            Directory.CreateDirectory(Path.GetDirectoryName(log)!);
            using var writer = new StreamWriter(log)
            {
                AutoFlush = true,
            };
            var logWriter = TextWriter.Synchronized(writer);
            var metadata = typeof(EditorStartup).Assembly.GetCustomAttributes<AssemblyMetadataAttribute>();
            string Read(string key) => metadata.SingleOrDefault(attribute => attribute.Key == "libe." + key)?.Value
                ?? throw new InvalidOperationException($"The editor build does not identify {key}.");
            var engine = Read("EngineRoot");
            var dotnetName = OperatingSystem.IsWindows() ? "dotnet.exe" : "dotnet";
            var dotnet = Path.GetFullPath(Path.Combine(RuntimeEnvironment.GetRuntimeDirectory(), "..", "..", "..", dotnetName));
            var build = new ProcessStartInfo(File.Exists(dotnet) ? dotnet : dotnetName)
            {
                WorkingDirectory = m_project.Root,
                UseShellExecute = false,
                CreateNoWindow = true,
                RedirectStandardInput = true,
                RedirectStandardOutput = true,
                RedirectStandardError = true,
                StandardOutputEncoding = Encoding.UTF8,
                StandardErrorEncoding = Encoding.UTF8,
            };
            string[] arguments;
            if (destination is null)
            {
                if (!string.Equals(Read("GameManifest"), m_project.ManifestPath, StringComparison.OrdinalIgnoreCase))
                {
                    throw new InvalidOperationException("Open the project with its own editor target to refresh game code.");
                }
                logWriter.WriteLine($"Refreshing {m_project.Name}.");
                arguments =
                [
                    Read("BuildTool"), "build", "--project", m_project.ManifestPath, "--engine", engine,
                    "--target", Read("EditorTarget"), "--platform", "Windows",
                    "--configuration", Read("EditorConfiguration"), "--module", Read("NativeGameModule"),
                ];
            }
            else
            {
                var tool = Path.Combine(engine, "Source", "Tools", "BuildTool", "BuildTool.csproj");
                if (!File.Exists(tool))
                {
                    throw new FileNotFoundException("Could not locate the BuildTool project.", tool);
                }
                var target = platform switch
                {
                    PackagePlatform.Desktop => OperatingSystem.IsWindows() ? "Windows" : OperatingSystem.IsMacOS() ? "MacOS" : "Linux",
                    PackagePlatform.Android => "Android",
                    PackagePlatform.Ios => "iOS",
                    PackagePlatform.IosSimulator => "iOSSimulator",
                    _ => throw new ArgumentOutOfRangeException(nameof(platform)),
                };
                logWriter.WriteLine($"Packaging {m_project.Name} for {target} into {destination}.");
                arguments =
                [
                    "run", "--project", tool, "--no-launch-profile", "--", "package",
                    "--project", m_project.ManifestPath, "--engine", engine, "--platform", target,
                    "--output", destination, "--editor-progress", "true",
                ];
            }
            foreach (var argument in arguments)
            {
                build.ArgumentList.Add(argument);
            }
            if (destination is not null && m_project.PlayerTarget is { Length: > 0 } playerTarget)
            {
                build.ArgumentList.Add("--target");
                build.ArgumentList.Add(playerTarget);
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
            if (destination is null || !run || cancellationToken.IsCancellationRequested)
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
