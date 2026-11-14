using BuildTool.Generation;
using BuildTool.ProjectModel;

namespace BuildTool;

internal static class Program
{
    private static async Task<int> Main(string[] args)
    {
        if (args.Length == 0 || args is ["--help"] or ["-h"])
        {
            Console.WriteLine("BuildTool generate --project <directory|libe.project.json> --target <name> [--platform Windows|Linux] [--architecture x64]");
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
            if (args[0] != "generate")
            {
                throw new InvalidOperationException($"Unknown command '{args[0]}'. Use --help.");
            }

            var options = new Dictionary<string, string>(StringComparer.Ordinal);
            for (var i = 1; i < args.Length; i += 2)
            {
                if (args[i] is not ("--project" or "--target" or "--platform" or "--architecture") ||
                    i + 1 == args.Length || args[i + 1].StartsWith("--") || !options.TryAdd(args[i], args[i + 1]))
                {
                    throw new InvalidOperationException($"Unknown, duplicate, or incomplete option: {args[i]}");
                }
            }

            string Required(string key) => options.TryGetValue(key, out var value) ? value
                : throw new InvalidOperationException($"Required option: {key}");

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
                options.GetValueOrDefault("--platform", "Windows"), options.GetValueOrDefault("--architecture", "x64"),
                cancellation.Token);
            var solution = project.Platform == "Windows"
                ? VisualStudioGenerator.Generate(project)
                : CMakeGenerator.Generate(project);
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
