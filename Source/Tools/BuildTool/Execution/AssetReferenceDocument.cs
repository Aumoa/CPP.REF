using YamlDotNet.RepresentationModel;

namespace BuildTool.Execution;

// Authored references carry their type so the pre-build planner can read them without gameplay code.
internal static class AssetReferenceDocument
{
    public const string Key = "$asset";
    public const string SchemaName = "libe::AssetRef";
    public const string SharedSchemaName = "libe::SharedAsset";

    private static YamlNode? Find(YamlMappingNode map, string key) =>
        map.Children.TryGetValue(new YamlScalarNode(key), out var node) ? node : null;

    public static (string Type, string Guid) Read(YamlNode node, string origin)
    {
        if (node is not YamlMappingNode { Children.Count: 1 } record ||
            Find(record, Key) is not YamlMappingNode { Children.Count: 2 } payload ||
            Find(payload, "type") is not YamlScalarNode { Value: { Length: > 0 } kind } ||
            Find(payload, "guid") is not YamlScalarNode { Value: { } guid } ||
            guid.Length != 0 && (!System.Guid.TryParseExact(guid, "D", out var id) ||
                id == System.Guid.Empty || id.ToString("D") != guid))
        {
            throw new InvalidDataException($"Invalid asset reference at {origin}. Expected an asset type and a canonical GUID or an empty string.");
        }
        return (kind, guid);
    }
}
