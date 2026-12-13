using BuildTool.Execution;
using BuildTool.Rules;
using BuildTool.Generation;
using BuildTool.ProjectModel;
using System.Text;

namespace BuildTool;

internal static class Program
{
    private static async Task<int> Main(string[] args)
    {
        if (Console.IsOutputRedirected)
        {
            Console.OutputEncoding = new UTF8Encoding(encoderShouldEmitUTF8Identifier: false);
        }
        using var cancellation = new CancellationTokenSource();
        ConsoleCancelEventHandler cancelHandler = (_, eventArgs) =>
        {
            eventArgs.Cancel = true;
            cancellation.Cancel();
        };
        Console.CancelKeyPress += cancelHandler;
        if (args.FirstOrDefault() == "package" &&
            args.Skip(1).Chunk(2).Any(pair => pair is ["--editor-progress", "true"]))
        {
            // EOF from the editor requests cooperative cancellation, including on editor exit.
            _ = Task.Run(async () =>
            {
                await Console.In.ReadLineAsync();
                try
                {
                    cancellation.Cancel();
                }
                catch (ObjectDisposedException)
                {
                    // Packaging finished before the input arrived.
                }
            });
        }

        try
        {
            return await RunAsync(args, Console.Out, Console.Error, cancellation.Token);
        }
        finally
        {
            Console.CancelKeyPress -= cancelHandler;
        }
    }

    internal static async Task<int> RunAsync(string[] args, TextWriter output, TextWriter error,
        CancellationToken cancellationToken)
    {
        if (args.Length == 0 || args is ["--help"] or ["-h"])
        {
            output.WriteLine("BuildTool init --project <new or empty game directory> [--name <game name>]");
            output.WriteLine("BuildTool generate|build|rebuild|clean|package --project <directory|*.libeproj> --target <name> [--platform Windows|Linux|MacOS|Android|iOS|iOSSimulator] [--architecture x64|arm64]");
            output.WriteLine("iOS and iOSSimulator require Apple silicon and Xcode. Package a Development WindowedExecutable for the simulator or an unsigned device bundle.");
            output.WriteLine("Android arm64 requires NDK_HOME. Packaging a WindowedExecutable requires ANDROID_HOME and JAVA_HOME and produces a Development test APK.");
            output.WriteLine("External game options: --engine <engine directory|*.libeproj>");
            output.WriteLine("Generate options: --ide visualstudio|vscode|plan; vscode also accepts --configuration and --compiler.");
            output.WriteLine("Build options: --configuration Debug|DebugGame|Development|Release (default Development) --compiler default|clang|gcc --jobs <count> --module <id>");
            output.WriteLine("Package options: --output <empty directory> --configuration Development|Release (default Release, mobile Development only) --compiler default|clang|gcc --jobs <count>");
            output.WriteLine("package may omit --target to use the game's player target.");
            return args.Length == 0 ? 1 : 0;
        }

        try
        {
            if (args[0] is not ("init" or "generate" or "build" or "rebuild" or "clean" or "package"))
            {
                throw new InvalidOperationException($"Unknown command '{args[0]}'. Use --help.");
            }

            var options = new Dictionary<string, string>(StringComparer.Ordinal);
            for (var i = 1; i < args.Length; i += 2)
            {
                if (args[i] is not ("--project" or "--engine" or "--name" or "--target" or "--platform" or "--architecture" or "--configuration" or "--compiler" or "--jobs" or "--module" or "--ide" or "--output" or "--editor-progress") ||
                    i + 1 == args.Length || args[i + 1].StartsWith("--") || !options.TryAdd(args[i], args[i + 1]))
                {
                    throw new InvalidOperationException($"Unknown, duplicate, or incomplete option: {args[i]}");
                }
            }

            string Required(string key) => options.TryGetValue(key, out var value) ? value
                : throw new InvalidOperationException($"Required option: {key}");

            if (args[0] == "init")
            {
                if (options.Keys.Any(key => key is not ("--project" or "--name")))
                {
                    throw new InvalidOperationException("init accepts only --project and --name.");
                }

                cancellationToken.ThrowIfCancellationRequested();
                var manifest = GameProjectInitializer.Initialize(Required("--project"), options.GetValueOrDefault("--name"));
                output.WriteLine($"Initialized {manifest}.");
                output.WriteLine("Use Scripts/GenerateProjects.ps1 or Scripts/GenerateProjects.sh in the game directory to generate editing projects.");
                return 0;
            }

            if (options.ContainsKey("--name"))
            {
                throw new InvalidOperationException("--name is only accepted by init.");
            }

            var hostPlatform = OperatingSystem.IsWindows() ? "Windows" : OperatingSystem.IsMacOS() ? "MacOS" : "Linux";
            var platform = options.GetValueOrDefault("--platform", hostPlatform);
            var ide = options.GetValueOrDefault("--ide", platform == "Windows" ? "visualstudio" : "plan");
            if (args[0] != "generate" && options.ContainsKey("--ide"))
            {
                throw new InvalidOperationException("--ide is only accepted by generate.");
            }

            if (args[0] == "generate" && (ide is not ("visualstudio" or "vscode" or "plan") ||
                options.Keys.Any(key => key is "--jobs" or "--module") ||
                (ide != "vscode" && options.Keys.Any(key => key is "--configuration" or "--compiler"))))
            {
                throw new InvalidOperationException("Invalid generate options. Use --ide visualstudio|vscode|plan; only vscode accepts --configuration and --compiler.");
            }

            if (args[0] != "package" && options.ContainsKey("--output"))
            {
                throw new InvalidOperationException("--output is only accepted by package.");
            }

            Action<string>? reportStage = null;
            if (options.TryGetValue("--editor-progress", out var editorProgress))
            {
                if (args[0] != "package" || editorProgress != "true")
                {
                    throw new InvalidOperationException("--editor-progress true is only accepted by package.");
                }
                reportStage = stage =>
                {
                    output.WriteLine("Package stage: " + stage);
                    output.Flush();
                };
            }

            cancellationToken.ThrowIfCancellationRequested();
            reportStage?.Invoke("EvaluateProject");
            var path = Manifest.ResolvePath(Required("--project"));
            var target = args[0] == "package" && !options.ContainsKey("--target")
                ? ResolvePlayerTarget(path) : Required("--target");
            var project = await EvaluatedProject.LoadAsync(path, target,
                platform,
                options.GetValueOrDefault("--architecture", platform is "Windows" or "Linux" ? "x64" : "arm64"),
                cancellationToken, options.TryGetValue("--engine", out var engine) ? Manifest.ResolvePath(engine) : null);
            var name = options.GetValueOrDefault("--configuration",
                args[0] == "package" && !project.IsMobile ? nameof(BuildConfiguration.Release) : nameof(BuildConfiguration.Development));
            if (!Enum.TryParse<BuildConfiguration>(name, out var configuration) || !Enum.IsDefined(configuration) || configuration.ToString() != name)
            {
                throw new InvalidOperationException("--configuration must be Debug, DebugGame, Development, or Release.");
            }

            if (args[0] != "generate")
            {
                if (!int.TryParse(options.GetValueOrDefault("--jobs", Environment.ProcessorCount.ToString()), out var jobs) || jobs < 1)
                {
                    throw new InvalidOperationException("--jobs must be a positive integer.");
                }

                await NativeBuilder.ExecuteAsync(project, configuration, args[0], options.GetValueOrDefault("--compiler", "default"),
                    options.GetValueOrDefault("--module"), jobs, cancellationToken, output, options.GetValueOrDefault("--output"),
                    reportStage);
                return 0;
            }

            var description = BuildDescriptionGenerator.Generate(project);
            var solution = ide switch
            {
                "vscode" => await VisualStudioCodeGenerator.GenerateAsync(project, configuration,
                    options.GetValueOrDefault("--compiler", "default"), cancellationToken),
                "visualstudio" when project.Platform == "Windows" => VisualStudioGenerator.Generate(project),
                "visualstudio" => throw new InvalidOperationException("Visual Studio generation requires --platform Windows."),
                _ => description,
            };
            output.WriteLine($"Generated {solution} (target {project.Target.Name}, {project.Platform}/{project.Architecture}).");
            return 0;
        }
        catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
        {
            error.WriteLine("BuildTool: cancelled.");
            return 130;
        }
        catch (NativeBuildFailedException exception)
        {
            foreach (var failure in exception.InnerExceptions)
            {
                error.WriteLine($"BuildTool: {failure.GetBaseException().Message.TrimEnd()}");
            }
            return 1;
        }
        catch (Exception exception)
        {
            error.WriteLine($"BuildTool: {exception.GetBaseException().Message}");
            return 1;
        }
    }

    private static string ResolvePlayerTarget(string path)
    {
        var manifest = Manifest.Load(path);
        if (manifest.PlayerTarget is { } target)
        {
            return target;
        }
        var executables = ProjectDiscovery.Scan(Path.GetDirectoryName(path)!).Targets
            .Where(definition => definition.OutputKind != TargetOutputKind.StaticLibrary && definition.Type != TargetType.Server).ToArray();
        return executables.FirstOrDefault(definition => definition.Name == manifest.Name + "Player")?.Name
            ?? (executables.Length == 1 ? executables[0].Name : throw new InvalidOperationException(
                "Set playerTarget in the game manifest or pass --target to identify its standalone executable."));
    }
}
