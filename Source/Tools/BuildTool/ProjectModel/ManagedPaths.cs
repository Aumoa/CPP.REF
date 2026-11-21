using BuildTool.Rules;

namespace BuildTool.ProjectModel;

internal static class ManagedPaths
{
    private static string Root(EvaluatedProject project) => Path.Combine(project.Root, "Artifacts", "Generated", "Bindings",
        project.Target.Name, project.Platform, project.Architecture);

    public static string ProjectPath(EvaluatedProject project, ManagedProjectModel pair) =>
        Path.Combine(Root(project), "Projects", pair.Module.Id, pair.AssemblyName + ".Managed.csproj");

    public static string GeneratedDirectory(EvaluatedProject project, BuildConfiguration configuration, ManagedProjectModel pair) =>
        Path.Combine(Root(project), configuration.ToString(), "Managed", pair.Module.Id);

    public static string OutputDirectory(EvaluatedProject project, string configuration) =>
        Path.Combine(project.Root, "Artifacts", "Bin", project.Target.Name, project.Platform, project.Architecture, configuration, "Managed");

    public static string Binary(EvaluatedProject project, BuildConfiguration configuration, ManagedProjectModel pair) =>
        Path.Combine(OutputDirectory(project, configuration.ToString()), pair.AssemblyName + ".dll");
}
