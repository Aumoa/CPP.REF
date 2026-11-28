using System.Text.Json;

namespace BuildTool.Execution;

internal sealed record FileDeployment(string Source, string Output, string StatePath, string Signature)
{
    public static async Task<FileDeployment?> PlanAsync(string source, string output, string state,
        CancellationToken cancellationToken)
    {
        var signature = ActionCache.Hash(JsonSerializer.Serialize(new
        {
            Source = source,
            Output = output,
        }));
        return await ActionCache.IsCurrentAsync(state, signature, [source], [output], cancellationToken)
            ? null : new(source, output, state, signature);
    }

    public async Task<string> ExecuteAsync(CancellationToken cancellationToken)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(StatePath)!);
        Directory.CreateDirectory(Path.GetDirectoryName(Output)!);
        File.Delete(StatePath);
        var temporary = Output + ".stage-" + Guid.NewGuid().ToString("N");
        try
        {
            await using (var input = File.OpenRead(Source))
            {
                await using var output = new FileStream(temporary, FileMode.CreateNew);
                await input.CopyToAsync(output, cancellationToken);
            }

            cancellationToken.ThrowIfCancellationRequested();
            File.Move(temporary, Output, overwrite: true);
            await ActionCache.SaveAsync(StatePath, Signature, [Source], [Output], cancellationToken);
            return "";
        }
        finally
        {
            File.Delete(temporary);
        }
    }
}
