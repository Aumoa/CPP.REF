using System.Text.RegularExpressions;
using BuildTool.Rules;

namespace BuildTool.ProjectModel;

internal sealed record Manifest(int SchemaVersion, string Name, ProjectOwner Owner, string? PlayerTarget = null)
{
    public const string Extension = ".libeproj";

    private static bool IsManifestPath(string path) => Path.GetExtension(path).Equals(Extension, StringComparison.OrdinalIgnoreCase);

    private static IEnumerable<string> ManifestFiles(string directory) => Directory.EnumerateFiles(directory).Where(IsManifestPath);

    public static bool IsProjectRoot(string directory) => ManifestFiles(directory).Any();

    public static string ResolvePath(string input)
    {
        var path = Path.GetFullPath(input);
        if (!Directory.Exists(path))
        {
            if (IsManifestPath(path))
            {
                return path;
            }

            throw new InvalidOperationException($"Expected a project directory or *{Extension}: {path}");
        }

        var manifests = ManifestFiles(path).Order(StringComparer.Ordinal).ToArray();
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
        if (manifest.PlayerTarget is { } target)
        {
            ValidateName(target);
            if (manifest.Owner != ProjectOwner.Game)
            {
                throw new InvalidOperationException("playerTarget is only supported in a Game manifest.");
            }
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
