using BuildTool.Execution;
using BuildTool.Rules;
using BuildTool.Generation;
using BuildTool.ProjectModel;

namespace BuildTool;

internal static class Program
{
    private static async Task<int> Main(string[] args)
    {
        if (args.Length == 0 || args is ["--help"] or ["-h"])
        {
            Console.WriteLine("BuildTool generate|build|rebuild|clean --project <directory|libe.project.json> --target <name> [--platform Windows|Linux|MacOS] [--architecture x64|arm64]");
            Console.WriteLine("Build options: --configuration Debug|Release --compiler default|clang|gcc --jobs <count> --module <id>");
            return args.Length == 0 ? 1 : 0;
        }

        using var cancellation = new CancellationTokenSource();
        ConsoleCancelEventHandler cancelHandler = (_, eventArgs) =>
        {
            eventArgs.Cancel = true;
            cancellation.Cancel();
        };
        Console.CancelKeyPress += cancelHandler;

        try
        {
            if (args[0] is not ("generate" or "build" or "rebuild" or "clean"))
            {
                throw new InvalidOperationException($"Unknown command '{args[0]}'. Use --help.");
            }

            var options = new Dictionary<string, string>(StringComparer.Ordinal);
            for (var i = 1; i < args.Length; i += 2)
            {
                if (args[i] is not ("--project" or "--target" or "--platform" or "--architecture" or "--configuration" or "--compiler" or "--jobs" or "--module") ||
                    i + 1 == args.Length || args[i + 1].StartsWith("--") || !options.TryAdd(args[i], args[i + 1]))
                {
                    throw new InvalidOperationException($"Unknown, duplicate, or incomplete option: {args[i]}");
                }
            }

            string Required(string key) => options.TryGetValue(key, out var value) ? value
                : throw new InvalidOperationException($"Required option: {key}");

            if (args[0] == "generate" && options.Keys.Any(key => key is "--configuration" or "--compiler" or "--jobs" or "--module"))
            {
                throw new InvalidOperationException("Build options are not accepted by generate.");
            }

            var path = Path.GetFullPath(Required("--project"));
            if (Directory.Exists(path))
            {
                path = Path.Combine(path, "libe.project.json");
            }

            if (Path.GetFileName(path) != "libe.project.json")
            {
                throw new InvalidOperationException("Project manifest must be named libe.project.json.");
            }

            var project = await EvaluatedProject.LoadAsync(path, Required("--target"),
                options.GetValueOrDefault("--platform", OperatingSystem.IsWindows() ? "Windows" : OperatingSystem.IsMacOS() ? "MacOS" : "Linux"),
                options.GetValueOrDefault("--architecture", OperatingSystem.IsMacOS() ? "arm64" : "x64"),
                cancellation.Token);
            if (args[0] != "generate")
            {
                var name = options.GetValueOrDefault("--configuration", "Debug");
                if (!Enum.TryParse<BuildConfiguration>(name, out var configuration) || !Enum.IsDefined(configuration) || configuration.ToString() != name)
                {
                    throw new InvalidOperationException("--configuration must be Debug or Release.");
                }

                if (!int.TryParse(options.GetValueOrDefault("--jobs", Environment.ProcessorCount.ToString()), out var jobs) || jobs < 1)
                {
                    throw new InvalidOperationException("--jobs must be a positive integer.");
                }

                await NativeBuilder.ExecuteAsync(project, configuration, args[0], options.GetValueOrDefault("--compiler", "default"),
                    options.GetValueOrDefault("--module"), jobs, cancellation.Token);
                return 0;
            }

            var description = BuildDescriptionGenerator.Generate(project);
            var solution = project.Platform == "Windows"
                ? VisualStudioGenerator.Generate(project)
                : description;
            Console.WriteLine($"Generated {solution} (target {project.Target.Name}, {project.Platform}/{project.Architecture}).");
            return 0;
        }
        catch (OperationCanceledException) when (cancellation.IsCancellationRequested)
        {
            Console.Error.WriteLine("BuildTool: cancelled.");
            return 130;
        }
        catch (Exception exception)
        {
            Console.Error.WriteLine($"BuildTool: {exception.GetBaseException().Message}");
            return 1;
        }
        finally
        {
            Console.CancelKeyPress -= cancelHandler;
        }
    }
}
