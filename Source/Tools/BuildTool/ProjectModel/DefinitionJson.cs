using System.Text.Json;
using System.Text.Json.Serialization;

namespace BuildTool.ProjectModel;

internal static class DefinitionJson
{
    public static T Read<T>(string path) where T : class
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

        try
        {
            return JsonSerializer.Deserialize<T>(File.ReadAllText(path), options)
                ?? throw new InvalidOperationException($"Definition is empty: {path}");
        }
        catch (JsonException exception)
        {
            throw new InvalidOperationException($"Invalid JSON definition '{path}': {exception.Message}");
        }
    }
}
