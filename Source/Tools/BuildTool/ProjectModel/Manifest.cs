using System.Text.RegularExpressions;
using BuildTool.Rules;

namespace BuildTool.ProjectModel;

internal sealed record Manifest(int SchemaVersion, string Name, ProjectOwner Owner)
{
    public static Manifest Load(string path)
    {
        var manifest = DefinitionJson.Read<Manifest>(path);
        if (manifest.SchemaVersion != 3)
        {
            throw new InvalidOperationException($"Unsupported manifest schemaVersion: {manifest.SchemaVersion}. Expected 3 with convention-based discovery.");
        }

        ValidateName(manifest.Name);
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
