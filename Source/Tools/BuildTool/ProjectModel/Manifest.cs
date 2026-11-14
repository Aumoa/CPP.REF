using System.Text.Json;
using System.Text.Json.Serialization;
using System.Text.RegularExpressions;
using BuildTool.Rules;

namespace BuildTool.ProjectModel;

internal sealed record ModuleRegistration(string Rules, string Type);

internal sealed record TargetDefinition(string Name, TargetOutputKind OutputKind, string[] Modules);

internal sealed record Manifest(
    int SchemaVersion, string Name, ProjectOwner Owner,
    ModuleRegistration[] Modules, string[] Tools, TargetDefinition[] Targets)
{
    public static Manifest Load(string path)
    {
        var options = new JsonSerializerOptions
        {
            PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
            UnmappedMemberHandling = JsonUnmappedMemberHandling.Disallow,
            RespectNullableAnnotations = true,
            RespectRequiredConstructorParameters = true,
            Converters =
            {
                new JsonStringEnumConverter(allowIntegerValues: false),
            },
        };
        var manifest = JsonSerializer.Deserialize<Manifest>(File.ReadAllText(path), options)
            ?? throw new InvalidOperationException("Project manifest is empty.");
        if (manifest.SchemaVersion != 1)
        {
            throw new InvalidOperationException($"Unsupported schemaVersion: {manifest.SchemaVersion}.");
        }

        ValidateName(manifest.Name);
        if (manifest.Modules.Length == 0 || manifest.Targets.Length == 0)
        {
            throw new InvalidOperationException("At least one module and target are required.");
        }

        foreach (var target in manifest.Targets)
        {
            ValidateName(target.Name);
            if (target.Modules.Length != 1)
            {
                throw new InvalidOperationException("A StaticLibrary target currently requires exactly one entry module.");
            }

            foreach (var id in target.Modules)
            {
                ValidateName(id);
            }
        }

        if (manifest.Targets.Select(t => t.Name).Distinct(StringComparer.OrdinalIgnoreCase).Count() != manifest.Targets.Length)
        {
            throw new InvalidOperationException("Duplicate target names.");
        }

        if (manifest.Modules.Select(m => m.Type).Distinct(StringComparer.Ordinal).Count() != manifest.Modules.Length)
        {
            throw new InvalidOperationException("Duplicate module rule types.");
        }

        foreach (var module in manifest.Modules)
        {
            if (!module.Rules.EndsWith(".Module.cs", StringComparison.Ordinal) || string.IsNullOrWhiteSpace(module.Type))
            {
                throw new InvalidOperationException("Each module needs a *.Module.cs rules path and a C# type name.");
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
