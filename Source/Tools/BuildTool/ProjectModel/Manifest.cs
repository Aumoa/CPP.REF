using System.Text.RegularExpressions;
using BuildTool.Rules;

namespace BuildTool.ProjectModel;

internal sealed record Manifest(int SchemaVersion, string Name, ProjectOwner Owner)
{
    public const string LegacyFileName = "libe.project.json";
    public const string GameExtension = ".libeproj";

    private static IEnumerable<string> GameFiles(string directory) => Directory.EnumerateFiles(directory)
        .Where(path => path.EndsWith(GameExtension, StringComparison.OrdinalIgnoreCase));

    public static bool IsProjectRoot(string directory) =>
        File.Exists(Path.Combine(directory, LegacyFileName)) || GameFiles(directory).Any();

    public static string ResolvePath(string input)
    {
        var path = Path.GetFullPath(input);
        if (!Directory.Exists(path))
        {
            if (Path.GetFileName(path) == LegacyFileName ||
                path.EndsWith(GameExtension, StringComparison.OrdinalIgnoreCase))
            {
                return path;
            }

            throw new InvalidOperationException($"Expected a project directory, *{GameExtension}, or {LegacyFileName}: {path}");
        }

        var legacy = Path.Combine(path, LegacyFileName);
        var manifests = GameFiles(path).Append(legacy).Where(File.Exists).Order(StringComparer.Ordinal).ToArray();
        return manifests.Length switch
        {
            1 => manifests[0],
            0 => throw new InvalidOperationException($"No project manifest in '{path}'. Use 'BuildTool init --project <directory>' to initialize an empty folder."),
            _ => throw new InvalidOperationException($"Multiple project manifests in '{path}': {string.Join(", ", manifests.Select(Path.GetFileName))}. Pass the manifest path explicitly."),
        };
    }

    public static Manifest Load(string path)
    {
        var manifest = DefinitionJson.Read<Manifest>(path);
        if (manifest.SchemaVersion != 3)
        {
            throw new InvalidOperationException($"Unsupported manifest schemaVersion: {manifest.SchemaVersion}. Expected 3 with convention-based discovery.");
        }

        ValidateName(manifest.Name);
        if (path.EndsWith(GameExtension, StringComparison.OrdinalIgnoreCase) && manifest.Owner != ProjectOwner.Game)
        {
            throw new InvalidOperationException($"'{path}' must have owner 'Game'.");
        }

        return manifest;
    }

    public static void ValidateName(string name)
    {
        // These IDs are also safe, portable generated file and solution names.
        if (string.IsNullOrWhiteSpace(name) || !Regex.IsMatch(name, @"^[A-Za-z][A-Za-z0-9_]*(\.[A-Za-z][A-Za-z0-9_]*)*$") ||
            name.Split('.').Any(part => Regex.IsMatch(part, @"^(CON|PRN|AUX|NUL|COM[0-9]|LPT[0-9])$", RegexOptions.IgnoreCase)))
        {
            throw new InvalidOperationException($"Invalid project, target, or module name: '{name}'.");
        }
    }

    public static string InputPath(string root, string relative)
    {
        if (string.IsNullOrWhiteSpace(relative) || Path.IsPathRooted(relative))
        {
            throw new InvalidOperationException($"Expected a relative project path: '{relative}'.");
        }

        var full = Path.GetFullPath(relative, root);
        var within = Path.GetRelativePath(root, full);
        if (within == ".." || within.StartsWith(".." + Path.DirectorySeparatorChar) || Path.IsPathRooted(within))
        {
            throw new InvalidOperationException($"Path escapes its owning project: '{relative}'.");
        }

        return full;
    }
}
