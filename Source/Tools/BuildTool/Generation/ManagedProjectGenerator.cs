using System.Text;
using System.Xml.Linq;
using BuildTool.ProjectModel;
using BuildTool.Rules;
using static BuildTool.ProjectModel.ManagedPaths;

namespace BuildTool.Generation;

internal static class ManagedProjectGenerator
{
    public static void Generate(EvaluatedProject project)
    {
        var models = project.Configurations.ToDictionary(configuration => configuration.Name,
            configuration => ManagedProjectModel.Create(project, configuration));
        foreach (var configuration in project.Configurations)
        {
            ManagedBindingGenerator.Generate(project, configuration.Name, models[configuration.Name]);
            NativeBindingGenerator.Generate(project, configuration, configuration.Modules.Values);
        }
        var outputs = new SortedDictionary<string, string>(StringComparer.Ordinal);
        foreach (var pair in models[project.Configurations[0].Name])
        {
            var path = ProjectPath(project, pair);
            var directory = Path.GetDirectoryName(path)!;
            string Relative(string input) => Path.GetRelativePath(directory, input).Replace('\\', '/');
            static XElement E(string name, string value) => new(name, value);
            var obj = Path.Combine(project.Root, "Artifacts", "Obj", project.Target.Name, project.Platform, project.Architecture,
                "$(Configuration)", "Managed", pair.Module.Id).Replace('\\', '/') + "/";
            var xml = new XElement("Project",
                new XElement("PropertyGroup",
                    new XElement("Configuration", new XAttribute("Condition", "'$(Configuration)' == ''"), "Debug"),
                    E("ImportDirectoryBuildProps", "false"), E("ImportDirectoryBuildTargets", "false"),
                    E("BaseIntermediateOutputPath", obj), E("MSBuildProjectExtensionsPath", obj)),
                new XElement("Import", new XAttribute("Project", "Sdk.props"), new XAttribute("Sdk", "Microsoft.NET.Sdk")),
                new XElement("PropertyGroup",
                    E("TargetFramework", "net11.0"), E("LangVersion", "13.0"),
                    E("OutputType", "Library"), E("AssemblyName", pair.AssemblyName), E("RootNamespace", "libe"),
                    E("Configurations", "Debug;Release"), E("Platforms", "AnyCPU"),
                    E("ImplicitUsings", "disable"), E("Nullable", "enable"),
                    E("AllowUnsafeBlocks", "true"), E("EnableDefaultItems", "false"),
                    E("GenerateAssemblyInfo", "false"), E("GenerateTargetFrameworkAttribute", "false"), E("Deterministic", "true"),
                    E("AppendTargetFrameworkToOutputPath", "false"), E("AppendRuntimeIdentifierToOutputPath", "false"),
                    E("OutputPath", OutputDirectory(project, "$(Configuration)").Replace('\\', '/') + "/"),
                    E("IntermediateOutputPath", obj), E("RestorePackagesPath", Path.Combine(project.Root, "Artifacts", "Packages").Replace('\\', '/'))));
            foreach (var configuration in project.Configurations)
            {
                var current = models[configuration.Name].Single(item => item.Module.Id == pair.Module.Id);
                var condition = new XAttribute("Condition", $"'$(Configuration)' == '{configuration.Name}'");
                var items = new XElement("ItemGroup", condition);
                foreach (var source in current.Sources)
                {
                    items.Add(new XElement("Compile", new XAttribute("Include", Relative(source)),
                        E("Link", Path.GetRelativePath(current.Module.Directory, source).Replace('\\', '/'))));
                }
                items.Add(new XElement("Compile", new XAttribute("Include", Relative(GeneratedDirectory(project, configuration.Name, current)) + "/**/*.cs"),
                    E("Link", "Generated/%(RecursiveDir)%(Filename)%(Extension)")));
                foreach (var reference in current.References)
                {
                    var provider = models[configuration.Name].Single(item => item.Module.Id.Equals(reference, StringComparison.OrdinalIgnoreCase));
                    items.Add(new XElement("ProjectReference", new XAttribute("Include", Relative(ProjectPath(project, provider)))));
                }
                xml.Add(items);
            }
            xml.Add(new XElement("Import", new XAttribute("Project", "Sdk.targets"), new XAttribute("Sdk", "Microsoft.NET.Sdk")));
            outputs.Add(path, xml + "\n");
        }
        foreach (var (path, content) in outputs)
        {
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            if (!File.Exists(path) || File.ReadAllText(path) != content)
            {
                File.WriteAllText(path, content, new UTF8Encoding(false));
            }
        }
    }
}
