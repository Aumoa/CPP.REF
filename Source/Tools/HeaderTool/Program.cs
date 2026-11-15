namespace HeaderTool;

internal static class Program
{
    private static async Task<int> Main(string[] args)
    {
        if (args is ["--help"] or ["-h"])
        {
            Console.WriteLine("HeaderTool generate --project <directory> --module <qualified-id> --module-directory <path>");
            return 0;
        }

        try
        {
            if (args.Length == 0 || args[0] != "generate" || (args.Length - 1) % 2 != 0)
            {
                throw new InvalidOperationException("Expected generate followed by --project, --module, and --module-directory options.");
            }

            var options = new Dictionary<string, string>(StringComparer.Ordinal);
            for (var index = 1; index < args.Length; index += 2)
            {
                if (args[index] is not ("--project" or "--module" or "--module-directory") ||
                    args[index + 1].StartsWith("--", StringComparison.Ordinal) ||
                    !options.TryAdd(args[index], args[index + 1]))
                {
                    throw new InvalidOperationException($"Unknown, duplicate, or incomplete option: {args[index]}");
                }
            }

            string Required(string name) => options.TryGetValue(name, out var value)
                ? value
                : throw new InvalidOperationException($"Required option: {name}");

            var projectRoot = Path.GetFullPath(Required("--project"));
            var module = Required("--module");
            var moduleDirectory = Path.GetFullPath(Required("--module-directory"), projectRoot);
            var outputDirectory = Path.Combine(projectRoot, "Artifacts", "Generated", "Reflection", "Standalone", module);
            var sources = await MetadataGenerator.GenerateCppAsync(projectRoot, module, moduleDirectory, outputDirectory, CancellationToken.None);
            Console.WriteLine($"Generated {sources.Length} reflection source files under {Path.GetRelativePath(projectRoot, outputDirectory)}.");
            return 0;
        }
        catch (Exception exception)
        {
            Console.Error.WriteLine($"HeaderTool: {exception.GetBaseException().Message}");
            return 1;
        }
    }
}
