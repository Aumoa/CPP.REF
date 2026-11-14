using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace BuildTool.Execution;

internal sealed record ActionState(int Version, string Signature,
    Dictionary<string, string> Inputs, Dictionary<string, string> Outputs);

internal static class ActionCache
{
    public static string Hash(string value) => Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(value)));

    public static async Task<Dictionary<string, string>> SnapshotAsync(IEnumerable<string> paths, CancellationToken cancellationToken)
    {
        var result = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (var path in paths.Select(Path.GetFullPath).Distinct(StringComparer.Ordinal).Order(StringComparer.Ordinal))
        {
            await using var stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read,
                65536, FileOptions.Asynchronous | FileOptions.SequentialScan);
            result.Add(path, Convert.ToHexString(await SHA256.HashDataAsync(stream, cancellationToken)));
        }

        return result;
    }

    public static string Signature(NativeCommand command, string installationIdentity, string searchIdentity) => Hash(
        JsonSerializer.Serialize(new
        {
            command.Executable,
            command.Arguments,
            command.WorkingDirectory,
            Environment = NativeCommand.EffectiveEnvironment(command.Environment).OrderBy(pair => pair.Key, StringComparer.Ordinal),
            Installation = installationIdentity,
            Search = searchIdentity,
        }));

    public static async Task<bool> IsCurrentAsync(string statePath, string signature, IEnumerable<string> requiredInputs,
        IEnumerable<string> requiredOutputs, CancellationToken cancellationToken)
    {
        try
        {
            var state = JsonSerializer.Deserialize<ActionState>(await File.ReadAllTextAsync(statePath, cancellationToken));
            if (state is null || state.Inputs is null || state.Outputs is null || state.Version != 1 || state.Signature != signature ||
                !requiredInputs.All(path => state.Inputs.ContainsKey(Path.GetFullPath(path))) ||
                !state.Outputs.Keys.ToHashSet(StringComparer.Ordinal).SetEquals(requiredOutputs.Select(Path.GetFullPath)))
            {
                return false;
            }

            foreach (var expected in new[]
            {
                state.Inputs,
                state.Outputs
            })
            {
                var actual = await SnapshotAsync(expected.Keys, cancellationToken);
                if (actual.Any(pair => pair.Value != expected[pair.Key]))
                {
                    return false;
                }
            }

            return true;
        }
        catch (Exception exception) when (exception is IOException or JsonException or UnauthorizedAccessException)
        {
            return false;
        }
    }

    public static async Task SaveAsync(string statePath, string signature, IEnumerable<string> inputs,
        IEnumerable<string> outputs, CancellationToken cancellationToken)
    {
        var state = new ActionState(1, signature, await SnapshotAsync(inputs, cancellationToken),
            await SnapshotAsync(outputs, cancellationToken));
        var temporary = statePath + ".tmp";
        await File.WriteAllTextAsync(temporary, JsonSerializer.Serialize(state), cancellationToken);
        File.Move(temporary, statePath, overwrite: true);
    }

    // Include-directory membership matters as well as known file content: a new earlier header can shadow an old one.
    public static string SearchIdentity(IEnumerable<string> roots, CancellationToken cancellationToken)
    {
        var entries = new SortedSet<string>(StringComparer.Ordinal);
        var options = new EnumerationOptions
        {
            RecurseSubdirectories = true,
            AttributesToSkip = FileAttributes.ReparsePoint,
            IgnoreInaccessible = false,
        };
        foreach (var root in roots.Distinct(StringComparer.Ordinal))
        {
            entries.Add(root + ":" + Directory.Exists(root));
            if (Directory.Exists(root))
            {
                foreach (var path in Directory.EnumerateFileSystemEntries(root, "*", options))
                {
                    cancellationToken.ThrowIfCancellationRequested();
                    entries.Add(path);
                }
            }
        }

        return Hash(string.Join('\n', entries));
    }
}
