namespace BuildTool.ProjectModel;

internal static class GameProjectInitializer
{
    public static string Initialize(string directory, string? name)
    {
        var root = Path.TrimEndingDirectorySeparator(Path.GetFullPath(directory));
        if (!Directory.Exists(root) || Directory.EnumerateFileSystemEntries(root).Any())
        {
            throw new InvalidOperationException($"Game initialization requires an existing empty directory: {root}");
        }

        name ??= Path.GetFileName(root);
        Manifest.ValidateName(name);
        var moduleId = name + ".Game";
        var moduleDirectory = Path.Combine(root, "Source", "Game");
        var privateDirectory = Path.Combine(moduleDirectory, "Private");
        var targetDirectory = Path.Combine(root, "Targets");
        var manifestPath = Path.Combine(root, name + Manifest.GameExtension);

        Directory.CreateDirectory(privateDirectory);
        Directory.CreateDirectory(targetDirectory);
        WriteNewFile(Path.Combine(moduleDirectory, "GameModule.Module.cs"), $$"""
            using BuildTool.Rules;

            public sealed class GameModule : ModuleRules
            {
                public override ModuleDefinition Evaluate(BuildContext context) => new()
                {
                    Id = "{{moduleId}}",
                    Role = ModuleRole.Runtime,
                    PrivateIncludePaths = ["Private"],
                };
            }
            """);
        WriteNewFile(Path.Combine(privateDirectory, "Main.cpp"), """
            int main()
            {
                return 0;
            }
            """);
        WriteNewFile(Path.Combine(targetDirectory, name + ".Target.json"), $$"""
            {
              "schemaVersion": 1,
              "name": "{{name}}",
              "outputKind": "Executable",
              "entryModule": "{{moduleId}}"
            }
            """);
        WriteNewFile(Path.Combine(root, ".gitignore"), """
            /Artifacts/
            /*.slnx
            /*.code-workspace
            /.vs/
            /.vscode/
            """);
        WriteNewFile(manifestPath, $$"""
            {
              "schemaVersion": 3,
              "name": "{{name}}",
              "owner": "Game"
            }
            """);
        return manifestPath;
    }

    private static void WriteNewFile(string path, string contents)
    {
        using var stream = new FileStream(path, FileMode.CreateNew, FileAccess.Write);
        using var writer = new StreamWriter(stream);
        writer.WriteLine(contents);
    }
}
