using System.Collections.Immutable;
using System.Text.Json;
using BuildTool.Installations;
using BuildTool.ProjectModel;
using BuildTool.Rules;

namespace BuildTool.Execution;

internal sealed record Compilation(string Module, string Source, string Output, string Dependencies, NativeCommand Command);

// One command construction path for native execution and editing databases.
internal static class NativeCompilation
{
    public static async Task<Dictionary<string, ImmutableArray<string>>> GenerateReflectionAsync(
        EvaluatedProject project, BuildConfiguration configurationName, EvaluatedModule[] modules, CancellationToken cancellationToken)
    {
        var generatedSources = new Dictionary<string, ImmutableArray<string>>(StringComparer.Ordinal);
        foreach (var module in modules.Where(module => module.Definition.GenerateReflection))
        {
            var generatedDirectory = Path.Combine(project.Root, "Artifacts", "Generated", "Reflection",
                project.Target.Name, project.Platform, project.Architecture, configurationName.ToString(), module.Id);
            generatedSources[module.Id] = await HeaderTool.MetadataGenerator.GenerateCppAsync(
                module.ProjectRoot, module.Id, module.Directory, generatedDirectory, cancellationToken,
                module.PublicIncludes.Concat(module.PrivateIncludes).Where(path => !Path.GetRelativePath(project.Root, path)
                    .StartsWith("Artifacts" + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase)).ToArray(), module.ReflectedTypes,
                project.Root);
        }

        var configuration = project.Configurations.Single(value => value.Name == configurationName);
        foreach (var pair in Generation.NativeBindingGenerator.Generate(project, configuration, modules))
        {
            generatedSources[pair.Key] = generatedSources.GetValueOrDefault(pair.Key, []).AddRange(pair.Value);
        }
        return generatedSources;
    }

    public static Compilation[] Create(EvaluatedProject project, EvaluatedConfiguration configuration,
        EvaluatedModule[] modules, Installation installation, string objectRoot,
        IReadOnlyDictionary<string, ImmutableArray<string>> generatedSources)
    {
        return modules.SelectMany(module => module.Sources.Concat(generatedSources.GetValueOrDefault(module.Id, [])).Select(source =>
        {
            var directory = Path.Combine(objectRoot, module.Id, "Direct");
            var output = Path.Combine(directory, Path.GetFileNameWithoutExtension(source) + "-" +
                ActionCache.Hash(Path.GetRelativePath(project.Root, source))[..16] + installation.ObjectExtension);
            var dependencies = output + ".deps";
            return new Compilation(module.Id, source, output, dependencies,
                installation.Compile(project.Root, source, output, dependencies, ModuleSettings.For(configuration, module), configuration.Name));
        })).ToArray();
    }

    // Compilation databases cannot carry process environment overrides. Materialize the
    // equivalent SDK/include arguments so editor processes need no developer-shell setup.
    private static IEnumerable<string> EnvironmentArguments(NativeCommand command)
    {
        if (command.Environment.TryGetValue("SDKROOT", out var sdk))
        {
            yield return "-isysroot";
            yield return sdk;
        }

        if (command.Environment.TryGetValue("INCLUDE", out var includes))
        {
            foreach (var path in includes.Split(';', StringSplitOptions.RemoveEmptyEntries))
            {
                yield return "/I" + path;
            }
        }
    }

    public static string DatabaseDirectory(EvaluatedProject project, BuildConfiguration configuration) =>
        Path.Combine(project.Root, "Artifacts", "Projects", project.Target.Name, project.Platform,
            project.Architecture, configuration.ToString());

    public static async Task WriteDatabaseAsync(EvaluatedProject project, BuildConfiguration configuration,
        Compilation[] compilation, CancellationToken cancellationToken)
    {
        var content = JsonSerializer.Serialize(compilation.Select(action => new
        {
            directory = project.Root,
            file = action.Source,
            output = action.Output,
            arguments = new[]
            {
                action.Command.Executable
            }.Concat(action.Command.Arguments).Concat(EnvironmentArguments(action.Command)),
        }), new JsonSerializerOptions
        {
            WriteIndented = true,
        }) + "\n";
        var directory = DatabaseDirectory(project, configuration);
        Directory.CreateDirectory(directory);
        var path = Path.Combine(directory, "compile_commands.json");
        if (!File.Exists(path) || await File.ReadAllTextAsync(path, cancellationToken) != content)
        {
            await File.WriteAllTextAsync(path, content, cancellationToken);
        }
    }
}
