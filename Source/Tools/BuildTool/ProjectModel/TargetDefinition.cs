using System.Text.Json.Serialization;
using BuildTool.Rules;

namespace BuildTool.ProjectModel;

internal sealed record TargetDefinition(int SchemaVersion, string Name, TargetOutputKind OutputKind, string EntryModule,
    string? ScriptEntryPoint = null)
{
    [JsonIgnore]
    public string FilePath
    {
        get;
        init;
    } = string.Empty;

    public static TargetDefinition Load(string path)
    {
        if (!path.EndsWith(".Target.json", StringComparison.Ordinal))
        {
            throw new InvalidOperationException($"Expected a *.Target.json definition: {path}");
        }

        var target = DefinitionJson.Read<TargetDefinition>(path);
        if (target.SchemaVersion != 1)
        {
            throw new InvalidOperationException($"Unsupported target schemaVersion: {target.SchemaVersion} in {path}.");
        }

        Manifest.ValidateName(target.Name);
        Manifest.ValidateName(target.EntryModule);
        if (target.ScriptEntryPoint is not null && (target.OutputKind == TargetOutputKind.StaticLibrary ||
            !System.Text.RegularExpressions.Regex.IsMatch(target.ScriptEntryPoint, @"\A[A-Za-z_][A-Za-z0-9_]*(\.[A-Za-z_][A-Za-z0-9_]*)*\z")))
        {
            throw new InvalidOperationException($"scriptEntryPoint requires an executable target and a qualified C# type name: {path}");
        }
        return target with
        {
            FilePath = path,
        };
    }
}
