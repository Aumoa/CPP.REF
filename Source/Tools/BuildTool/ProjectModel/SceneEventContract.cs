using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace BuildTool.ProjectModel;

// Both generators consume the same validated, ordered contract snapshot.
internal sealed record SceneEventContract(string Name, int Id, int Schema, (string Name, string Type)[] Fields)
{
    public static SceneEventContract[] Read(string path)
    {
        using var document = JsonDocument.Parse(File.ReadAllBytes(path));
        var events = new List<SceneEventContract>();
        var ids = new HashSet<int>();
        foreach (var item in Members(document.RootElement))
        {
            var fields = Members(item.Value).Select(field => (Name: field.Name, Type: field.Value.GetString() switch
            {
                "int" => "int",
                "float" => "float",
                "bool" => "bool",
                _ => throw new InvalidOperationException($"{path}: expected int, float or bool for {item.Name}.{field.Name}."),
            })).ToArray();
            var id = Hash(item.Name);
            if (!ids.Add(id) || fields.Any(field => field.Name == item.Name))
            {
                throw new InvalidOperationException($"{path}: conflicting scene event name {item.Name}.");
            }
            var schema = Hash("v1:" + item.Name + ":" + string.Join(",", fields.Select(f => f.Name + ":" + f.Type)));
            events.Add(new(item.Name, id, schema, fields));
        }
        return events.ToArray();

        IEnumerable<JsonProperty> Members(JsonElement element)
        {
            if (element.ValueKind != JsonValueKind.Object)
            {
                throw new InvalidOperationException($"{path}: expected a scene event object.");
            }
            var names = new HashSet<string>(StringComparer.Ordinal);
            foreach (var property in element.EnumerateObject())
            {
                if (!Regex.IsMatch(property.Name, @"\A[A-Z][A-Za-z0-9]*\z") ||
                    property.Name is "EventId" or "Schema" or "Encode" or "Decode" or "Equals" or "GetHashCode" or "ToString" ||
                    !names.Add(property.Name))
                {
                    throw new InvalidOperationException($"{path}: invalid, reserved or duplicate event identifier {property.Name}.");
                }
                yield return property;
            }
            if (names.Count == 0)
            {
                throw new InvalidOperationException($"{path}: empty event contract or payload.");
            }
        }
    }

    private static int Hash(string value) =>
        BinaryPrimitives.ReadInt32LittleEndian(SHA256.HashData(Encoding.UTF8.GetBytes(value))) & int.MaxValue;

    public string Native()
    {
        var members = string.Join("\n", Fields.Select(f =>
            $"        {(f.Type == "int" ? "std::int32_t" : f.Type)} {f.Name} = {{}};"));
        var words = string.Join(",\n", Fields.Select(f => "                " + (f.Type switch
        {
            "float" => $"std::bit_cast<std::int32_t>({f.Name})",
            "bool" => $"{f.Name} ? 1 : 0",
            _ => f.Name,
        })));
        return $$"""
                struct {{Name}}
                {
                    static constexpr int EventId = {{Id}};
                    static constexpr int Schema = {{Schema}};
            {{members}}

                    std::array<std::int32_t, {{Fields.Length}}> Encode() const noexcept
                    {
                        return
                        {
            {{words}}
                        };
                    }
                };
            """;
    }

    public string Managed()
    {
        var parameters = string.Join(", ", Fields.Select(f => f.Type + " " + f.Name));
        var values = string.Join(", ", Fields.Select((f, i) => f.Type switch
        {
            "float" => $"global::System.BitConverter.Int32BitsToSingle(words[{i}])",
            "bool" => $"words[{i}] != 0",
            _ => $"words[{i}]",
        }));
        return $$"""
            public readonly record struct {{Name}}({{parameters}}) : global::libe.ISceneEvent<{{Name}}>
            {
                public static int EventId => {{Id}};
                public static int Schema => {{Schema}};

                public static {{Name}} Decode(global::System.ReadOnlySpan<int> words)
                {
                    if (words.Length != {{Fields.Length}})
                    {
                        throw new global::System.ArgumentException("Invalid {{Name}} payload length.");
                    }
                    return new({{values}});
                }
            }
            """;
    }
}
