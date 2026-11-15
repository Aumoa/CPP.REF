using System.Text;
using System.Text.Json;

namespace BuildTool.Installations;

internal static class DependencyFile
{
    public static string[] ReadMsvc(string text)
    {
        using var document = JsonDocument.Parse(text);
        var data = document.RootElement.GetProperty("Data");
        // C++ language modules/header units require a separate scheduling model.
        foreach (var name in new[]
        {
            "ImportedModules",
            "ImportedHeaderUnits"
        })
        {
            if (data.TryGetProperty(name, out var imports) && imports.GetArrayLength() != 0)
            {
                throw new InvalidOperationException("C++ language modules and header units are not supported yet.");
            }
        }

        return data.GetProperty("Includes").EnumerateArray().Select(value => value.GetString()!).ToArray();
    }

    public static string[] ReadDxc(string text)
    {
        // DXC writes one prerequisite per continued line without Make-escaping spaces.
        // Shader output paths are project-relative, so the first ": " is the target separator.
        var separator = text.IndexOf(": ", StringComparison.Ordinal);
        if (separator < 0)
        {
            throw new InvalidOperationException("Invalid DXC dependency file.");
        }

        return text[(separator + 2)..].Replace("\\\r\n", "\n").Replace("\\\n", "\n")
            .Split('\n', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
    }

    public static string[] ReadMake(string text)
    {
        // Commands use a fixed -MT dependency_target, so only the prerequisites need Make unescaping.
        var separator = text.IndexOf(':');
        if (separator < 0)
        {
            throw new InvalidOperationException("Invalid compiler dependency file.");
        }

        var paths = new List<string>();
        var token = new StringBuilder();
        var value = text[(separator + 1)..].Replace("\\\r\n", "").Replace("\\\n", "");
        for (var index = 0; index < value.Length; ++index)
        {
            var character = value[index];
            if (character == '\\' && index + 1 < value.Length)
            {
                token.Append(value[++index]);
            }
            else if (character == '$' && index + 1 < value.Length && value[index + 1] == '$')
            {
                token.Append('$');
                ++index;
            }
            else if (char.IsWhiteSpace(character))
            {
                if (token.Length != 0)
                {
                    paths.Add(token.ToString());
                    token.Clear();
                }
            }
            else
            {
                token.Append(character);
            }
        }

        if (token.Length != 0)
        {
            paths.Add(token.ToString());
        }

        if (paths.Count == 0)
        {
            throw new InvalidOperationException("Compiler dependency file contains no prerequisites.");
        }

        return paths.ToArray();
    }
}
