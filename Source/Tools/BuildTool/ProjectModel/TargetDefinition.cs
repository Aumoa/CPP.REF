using System.Text.Json.Serialization;
using BuildTool.Rules;

namespace BuildTool.ProjectModel;

internal sealed record TargetDefinition(int SchemaVersion, string Name, TargetOutputKind OutputKind, string EntryModule)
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
        return target with
        {
            FilePath = path,
        };
    }
}
