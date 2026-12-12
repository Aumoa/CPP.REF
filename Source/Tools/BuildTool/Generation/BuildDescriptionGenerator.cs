using System.Text.Json;
using BuildTool.Execution;
using BuildTool.ProjectModel;

namespace BuildTool.Generation;

// A diagnostic view of evaluated rules. Native builds always reevaluate the authored definitions.
internal static class BuildDescriptionGenerator
{
    public static string Generate(EvaluatedProject project)
    {
        ManagedProjectGenerator.Generate(project);
        var root = Path.Combine(project.Root, "Artifacts", "Projects", project.Target.Name, project.Platform, project.Architecture);
        string Relative(string path) => Path.GetRelativePath(project.Root, path).Replace('\\', '/');
        foreach (var configuration in project.Configurations)
        {
            var modules = configuration.Modules.Values.OrderBy(module => module.Id, StringComparer.Ordinal).Select(module => new
            {
                module.Id,
                Configuration = module.Configuration.ToString(),
                module.Definition.Role,
                module.Definition.ThirdPartyVersion,
                Sources = module.Sources.Select(Relative),
                Headers = module.Headers.Select(Relative),
                Includes = ModuleSettings.For(configuration, module).Includes.Select(Relative),
                Definitions = ModuleSettings.For(configuration, module).Definitions,
                module.Definition.PublicDependencies,
                module.Definition.PrivateDependencies,
                module.Definition.SystemLibraries,
                module.Definition.Frameworks,
                module.Definition.LinkWholeArchive,
                Shaders = module.Definition.Shaders.Select(shader => new
                {
                    Source = Relative(Path.GetFullPath(shader.Source, module.Directory)),
                    shader.EntryPoint,
                    shader.Profile,
                    shader.Name,
                }),
            });
            var content = JsonSerializer.Serialize(new
            {
                project.Target.Name,
                project.Target.EntryModule,
                project.Target.NativeGameModule,
                TargetType = project.Target.Type.ToString(),
                OutputKind = project.Target.OutputKind.ToString(),
                project.Platform,
                project.Architecture,
                Configuration = configuration.Name.ToString(),
                Standard = "c++23",
                ManagedProjects = ManagedProjectModel.Create(project, configuration).Select(pair => new
                {
                    NativeModule = pair.Module.Id,
                    pair.AssemblyName,
                    Project = Relative(ManagedPaths.ProjectPath(project, pair)),
                    Sources = pair.Sources.Select(Relative),
                    pair.References,
                    pair.Module.Definition.BindingMappings,
                }),
                Modules = modules,
            }, new JsonSerializerOptions
            {
                WriteIndented = true,
            }) + "\n";
            var path = Path.Combine(root, configuration.Name.ToString(), "build-plan.json");
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            if (!File.Exists(path) || File.ReadAllText(path) != content)
            {
                File.WriteAllText(path, content);
            }
        }

        return root;
    }
}
