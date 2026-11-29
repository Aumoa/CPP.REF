using BuildTool.ProjectModel;
using BuildTool.Rules;

namespace BuildTool.Execution;

internal static class ManagedHostDeployment
{
    public static string OutputPath(EvaluatedProject project, BuildConfiguration configuration)
    {
        var name = project.Platform switch
        {
            "Windows" => "nethost.dll",
            "MacOS" => "libnethost.dylib",
            _ => "libnethost.so",
        };
        return Path.Combine(project.Root, "Artifacts", "Bin", project.Target.Name, project.Platform,
            project.Architecture, configuration.ToString(), project.Target.EntryModule, name);
    }

    public static async Task<FileDeployment?> PlanAsync(EvaluatedProject project, BuildConfiguration configuration,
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
        var output = OutputPath(project, configuration);
        var name = Path.GetFileName(output);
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
        var state = Path.Combine(project.Root, "Artifacts", "Obj", partition, "ManagedHost", "deploy.state.json");
        return await FileDeployment.PlanAsync(source, output, state, cancellationToken);
    }
}
