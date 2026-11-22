using System.Collections.Immutable;
using System.Security.Cryptography;
using System.Text;
using BuildTool.ProjectModel;
using BuildTool.Rules;

namespace BuildTool.Generation;

internal static class NativeBindingGenerator
{
    public static Dictionary<string, ImmutableArray<string>> Generate(EvaluatedProject project,
        EvaluatedConfiguration configuration, IEnumerable<EvaluatedModule> selected)
    {
        var pairs = ManagedProjectModel.Create(project, configuration);
        var selectedIds = selected.Select(module => module.Id).ToHashSet(StringComparer.OrdinalIgnoreCase);
        var result = new Dictionary<string, ImmutableArray<string>>(StringComparer.OrdinalIgnoreCase);
        var functions = new List<string>();
        string DirectoryFor(string module) => Path.Combine(project.Root, "Artifacts", "Generated", "Bindings",
            project.Target.Name, project.Platform, project.Architecture, configuration.Name.ToString(), "Native", module);
        foreach (var pair in pairs)
        {
            var path = Path.Combine(DirectoryFor(pair.Module.Id), "ObjectFactories.gen.cpp");
            if (!pair.Classes.Any(type => type.HasObjectBinding))
            {
                if (File.Exists(path))
                {
                    File.Delete(path);
                }
                continue;
            }
            var name = "GetFactories_" + Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(pair.Module.Id)))[..16];
            functions.Add(name);
            if (selectedIds.Contains(pair.Module.Id))
            {
                Write(path, HeaderTool.ObjectBindingGenerator.GenerateFactories(pair.Classes, pair.Module.Directory, path, name));
                result[pair.Module.Id] = [path];
            }
        }
        var targetPath = Path.Combine(DirectoryFor(project.Target.EntryModule), "TargetObjectBindings.gen.cpp");
        if (functions.Count > 0 && selectedIds.Contains(project.Target.EntryModule))
        {
            Write(targetPath, HeaderTool.ObjectBindingGenerator.GenerateTarget(functions));
            result[project.Target.EntryModule] = result.GetValueOrDefault(project.Target.EntryModule, []).Add(targetPath);
        }
        else if (functions.Count == 0)
        {
            if (File.Exists(targetPath))
            {
                File.Delete(targetPath);
            }
        }
        return result;
    }

    private static void Write(string path, string content)
    {
        System.IO.Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        if (!File.Exists(path) || File.ReadAllText(path) != content)
        {
            File.WriteAllText(path, content, new UTF8Encoding(false));
        }
    }
}
