using System.Collections.Immutable;

namespace BuildTool.ProjectModel;

internal sealed record ProjectDiscovery(
    ImmutableArray<string> ModuleFiles,
    ImmutableArray<TargetDefinition> Targets,
    ImmutableArray<string> Tools)
{
    public static ProjectDiscovery Scan(string root)
    {
        var modules = Find(Path.Combine(root, "Source"), ".Module.cs")
            .Concat(Find(Path.Combine(root, "ThirdParty"), ".ThirdParty.cs"))
            .Order(StringComparer.Ordinal).ToImmutableArray();
        var targetFiles = Find(Path.Combine(root, "Targets"), ".Target.json");
        var tools = Find(Path.Combine(root, "Source", "Tools"), ".csproj");
        if (modules.IsEmpty || targetFiles.IsEmpty)
        {
            throw new InvalidOperationException("At least one *.Module.cs under Source and one *.Target.json under Targets are required.");
        }

        var targets = targetFiles.Select(TargetDefinition.Load).ToImmutableArray();
        if (targets.Select(target => target.Name).Distinct(StringComparer.OrdinalIgnoreCase).Count() != targets.Length)
        {
            throw new InvalidOperationException("Duplicate target names.");
        }

        return new(modules, targets, tools);
    }

    private static ImmutableArray<string> Find(string root, string suffix)
    {
        var files = new List<string>();

        void Visit(string directory)
        {
            if (!Directory.Exists(directory) ||
                (File.GetAttributes(directory) & FileAttributes.ReparsePoint) != 0 ||
                File.Exists(Path.Combine(directory, "libe.project.json")))
            {
                return;
            }

            foreach (var path in Directory.EnumerateFiles(directory).Order(StringComparer.Ordinal))
            {
                if (path.EndsWith(suffix, StringComparison.Ordinal) &&
                    (File.GetAttributes(path) & FileAttributes.ReparsePoint) == 0)
                {
                    files.Add(path);
                }
            }

            foreach (var child in Directory.EnumerateDirectories(directory).Order(StringComparer.Ordinal))
            {
                var name = Path.GetFileName(child);
                if (name.Equals("Artifacts", StringComparison.OrdinalIgnoreCase) ||
                    name.Equals("bin", StringComparison.OrdinalIgnoreCase) ||
                    name.Equals("obj", StringComparison.OrdinalIgnoreCase) ||
                    name.Equals(".git", StringComparison.OrdinalIgnoreCase) ||
                    name.Equals(".vs", StringComparison.OrdinalIgnoreCase))
                {
                    continue;
                }

                Visit(child);
            }
        }

        Visit(root);
        if (files.Distinct(StringComparer.OrdinalIgnoreCase).Count() != files.Count)
        {
            throw new InvalidOperationException($"Discovered paths differ only by case under {root}.");
        }

        return files.Order(StringComparer.Ordinal).ToImmutableArray();
    }
}
