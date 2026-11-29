using System.Diagnostics;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Text;

namespace libe;

internal sealed class PlayerBuildService(EditorStartup.EditorProject project) : EditorBuildService
{
    private enum State
    {
        Idle,
        Running,
        Succeeded,
        Launched,
        Failed,
        LaunchFailed,
    }

    private Task<State>? m_build;

    public override bool StartPackage(EditorText output, bool run)
    {
        if (m_build is { IsCompleted: false })
        {
            return false;
        }

        // The callback argument points into native storage and is valid only during this call.
        var destination = output.CopyText();
        m_build = Task.Run(() => PackageAsync(destination, run));
        return true;
    }

    public override int GetBuildState() => (int)(m_build switch
    {
        null => State.Idle,
        { IsCompletedSuccessfully: true } build => build.Result,
        { IsCompleted: true } => State.Failed,
        _ => State.Running,
    });

    private async Task<State> PackageAsync(string destination, bool run)
    {
        var log = Path.Combine(project.Root, "Artifacts", "Editor", "PlayerBuild.log");
        try
        {
            Directory.CreateDirectory(Path.GetDirectoryName(log)!);
            await File.WriteAllTextAsync(log, $"Packaging {project.Name} into {destination}.{Environment.NewLine}");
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
                RedirectStandardOutput = true,
                RedirectStandardError = true,
                StandardOutputEncoding = Encoding.UTF8,
                StandardErrorEncoding = Encoding.UTF8,
            };
            string[] arguments =
            [
                "run", "--project", tool, "--no-launch-profile", "--", "package",
                "--project", project.ManifestPath, "--engine", engine, "--output", destination,
            ];
            foreach (var argument in arguments)
            {
                build.ArgumentList.Add(argument);
            }

            using var process = Process.Start(build) ?? throw new InvalidOperationException("Could not start BuildTool.");
            var stdout = process.StandardOutput.ReadToEndAsync();
            var stderr = process.StandardError.ReadToEndAsync();
            await process.WaitForExitAsync();
            var output = await stdout;
            await File.AppendAllTextAsync(log, output + await stderr);
            if (process.ExitCode != 0)
            {
                Console.Error.WriteLine($"BuildTool exited with code {process.ExitCode}. See {log}");
                return State.Failed;
            }
            if (!run)
            {
                return State.Succeeded;
            }

            try
            {
                const string executablePrefix = "Package executable: ";
                using var lines = new StringReader(output);
                string? executable = null;
                while (lines.ReadLine() is { } line)
                {
                    if (line.StartsWith(executablePrefix, StringComparison.Ordinal))
                    {
                        executable = line[executablePrefix.Length..];
                    }
                }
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
                using var game = Process.Start(new ProcessStartInfo(executable)
                {
                    WorkingDirectory = Path.GetDirectoryName(executable)!,
                    UseShellExecute = false,
                }) ?? throw new InvalidOperationException("Could not start the packaged game.");
                return State.Launched;
            }
            catch (Exception error)
            {
                await File.AppendAllTextAsync(log, error + Environment.NewLine);
                Console.Error.WriteLine(error);
                return State.LaunchFailed;
            }
        }
        catch (Exception error)
        {
            Console.Error.WriteLine(error);
            if (File.Exists(log))
            {
                await File.AppendAllTextAsync(log, error + Environment.NewLine);
            }
            return State.Failed;
        }
    }
}
