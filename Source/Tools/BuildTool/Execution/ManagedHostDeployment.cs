using System.Text.Json;
using BuildTool.ProjectModel;
using BuildTool.Rules;

namespace BuildTool.Execution;

internal sealed record ManagedHostDeployment(string Source, string Output, string StatePath, string Signature)
{
    public static async Task<ManagedHostDeployment?> PlanAsync(EvaluatedProject project, BuildConfiguration configuration,
        CancellationToken cancellationToken)
    {
        if (project.Target.ScriptEntryPoint is null)
        {
            return null;
        }
        var rid = project.Platform switch
        {
            "Windows" => "win-" + project.Architecture,
            "Linux" => "linux-" + project.Architecture,
            "MacOS" => "osx-" + project.Architecture,
            _ => throw new NotSupportedException("Desktop .NET hosting is unavailable for " + project.Platform),
        };
        var name = project.Platform switch
        {
            "Windows" => "nethost.dll",
            "MacOS" => "libnethost.dylib",
            _ => "libnethost.so",
        };
        var framework = ManagedFramework.Discover();
        var root = Path.GetFullPath(Path.Combine(Path.GetDirectoryName(framework.Paths[0])!, "..", "..", "..", "..", ".."));
        var pack = Path.Combine(root, "packs", "Microsoft.NETCore.App.Host." + rid);
        var source = Directory.Exists(pack) ? Directory.EnumerateDirectories(pack)
            .Select(path => (Path: path, Version: Version.TryParse(Path.GetFileName(path), out var version) ? version : null))
            .Where(item => item.Version is { Major: 11, Minor: 0 }).OrderByDescending(item => item.Version)
            .Select(item => Path.Combine(item.Path, "runtimes", rid, "native", name)).FirstOrDefault(File.Exists) : null;
        if (source is null)
        {
            throw new InvalidOperationException($"Desktop hosting requires the installed .NET 11 host pack: {pack}");
        }
        var partition = Path.Combine(project.Target.Name, project.Platform, project.Architecture, configuration.ToString());
        var output = Path.Combine(project.Root, "Artifacts", "Bin", partition, project.Target.EntryModule, name);
        var state = Path.Combine(project.Root, "Artifacts", "Obj", partition, "ManagedHost", "deploy.state.json");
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
        try
        {
            await using (var input = File.OpenRead(Source))
            {
                await using var output = File.Create(Output);
                await input.CopyToAsync(output, cancellationToken);
            }
            await ActionCache.SaveAsync(StatePath, Signature, [Source], [Output], cancellationToken);
            return "";
        }
        catch
        {
            File.Delete(Output);
            throw;
        }
    }
}
