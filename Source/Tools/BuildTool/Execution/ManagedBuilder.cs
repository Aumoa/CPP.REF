using System.Text.Json;
using BuildTool.Generation;
using BuildTool.ProjectModel;
using BuildTool.Rules;
using Microsoft.CodeAnalysis.CSharp;

namespace BuildTool.Execution;

internal sealed record ManagedBuildAction(string Output, string[] Inputs, string[] Outputs,
    string StatePath, string Signature, string AssemblyName, BuildConfiguration Configuration,
    string[] Sources, string[] References, ManagedFramework Framework, string DependencyManifest, string[] ManualTypes,
    string? RuntimeConfiguration, string[] Symbols);

internal static class ManagedBuilder
{
    // Bump for managed compilation changes that are not reflected in the signature or tracked inputs.
    private const string ManagedCompilerCacheVersion = "Roslyn managed v1";

    public static async Task<ManagedBuildAction[]> PlanAsync(EvaluatedProject project, EvaluatedConfiguration configuration,
        IEnumerable<EvaluatedModule> selected, CancellationToken cancellationToken, List<string>? packageFiles = null,
        List<string>? packageAssemblies = null)
    {
        var pairs = ManagedProjectModel.Create(project, configuration).ToDictionary(pair => pair.Module.Id, StringComparer.OrdinalIgnoreCase);
        var selectedIds = selected.Select(module => module.Id).Where(pairs.ContainsKey).ToArray();
        if (selectedIds.Length == 0)
        {
            return [];
        }
        var selectedPairs = new Dictionary<string, ManagedProjectModel>(StringComparer.OrdinalIgnoreCase);
        void Select(string id)
        {
            var pair = pairs[id];
            if (!selectedPairs.TryAdd(id, pair))
            {
                return;
            }
            foreach (var dependency in pair.References)
            {
                Select(dependency);
            }
        }
        foreach (var id in selectedIds)
        {
            Select(id);
        }
        ManagedBindingGenerator.Generate(project, configuration.Name, selectedPairs.Values);
        var framework = ManagedFramework.Discover();
        var compilerInputs = framework.Paths.Append(typeof(CSharpCompilation).Assembly.Location)
            .Append(typeof(Microsoft.CodeAnalysis.Compilation).Assembly.Location);
        var compilerIdentity = ActionCache.Hash(JsonSerializer.Serialize(await ActionCache.SnapshotAsync(compilerInputs, cancellationToken)));
        var actions = new List<ManagedBuildAction>();
        var visited = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var pending = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        async Task Visit(string id)
        {
            if (!visited.Add(id))
            {
                return;
            }
            var pair = pairs[id];
            foreach (var dependency in pair.References)
            {
                await Visit(dependency);
            }
            var binary = ManagedPaths.Binary(project, configuration.Name, pair);
            var state = Path.Combine(project.Root, "Artifacts", "Obj", project.Target.Name, project.Platform,
                project.Architecture, configuration.Name.ToString(), "Managed", pair.Module.Id, "build.state.json");
            var generated = ManagedPaths.GeneratedDirectory(project, configuration.Name, pair);
            var sources = pair.Sources.Concat(Directory.EnumerateFiles(generated, "*.cs", SearchOption.AllDirectories))
                .Distinct(StringComparer.Ordinal).Order(StringComparer.Ordinal).ToArray();
            var references = pair.References.Select(reference => ManagedPaths.Binary(project, configuration.Name, pairs[reference])).ToArray();
            var inputs = sources.Concat(pair.MappingInputs).Append(Path.Combine(generated, "BindingMappings.json"))
                .Concat(references).Distinct(StringComparer.Ordinal).Order(StringComparer.Ordinal).ToArray();
            string[] outputs = [binary, Path.ChangeExtension(binary, ".pdb"), Path.ChangeExtension(binary, ".deps.json")];
            var runtimeConfiguration = project.Target.ScriptEntryPoint is not null &&
                pair.Module.Id.Equals(project.Target.EntryModule, StringComparison.OrdinalIgnoreCase)
                ? """
                    {
                      "runtimeOptions": {
                        "tfm": "net11.0",
                        "framework": { "name": "Microsoft.NETCore.App", "version": "11.0.0" },
                        "rollForward": "LatestPatch"
                      }
                    }
                    """ + "\n" : null;
            if (runtimeConfiguration is not null)
            {
                outputs = [.. outputs, Path.ChangeExtension(binary, ".runtimeconfig.json")];
            }
            var closure = DependencyClosure(pair, pairs);
            var dependencies = DependencyManifest(closure, pairs);
            if (runtimeConfiguration is not null && packageFiles is not null)
            {
                var assemblies = closure.Values.Select(dependency => ManagedPaths.Binary(project, configuration.Name, dependency)).ToArray();
                packageFiles.AddRange(assemblies);
                packageAssemblies?.AddRange(assemblies);
                packageFiles.Add(Path.ChangeExtension(binary, ".deps.json"));
                packageFiles.Add(Path.ChangeExtension(binary, ".runtimeconfig.json"));
            }
            var manualTypes = pairs.Values.SelectMany(item => item.Module.Definition.BindingMappings)
                .Where(mapping => mapping.ProviderModule.Equals(id, StringComparison.OrdinalIgnoreCase))
                .Select(mapping => mapping.ManagedType.Replace("global::", ""))
                .Distinct(StringComparer.Ordinal).Order(StringComparer.Ordinal).ToArray();
            var symbols = ManagedCompiler.Symbols(pair.Module.Configuration, configuration.TargetType);
            var signature = ActionCache.Hash(JsonSerializer.Serialize(new
            {
                Compiler = ManagedCompilerCacheVersion,
                compilerIdentity,
                pair.AssemblyName,
                Configuration = pair.Module.Configuration,
                Symbols = symbols,
                Inputs = inputs,
                dependencies,
                runtimeConfiguration,
                manualTypes,
            }));
            if (pair.References.Any(pending.Contains) || !await ActionCache.IsCurrentAsync(state, signature, inputs, outputs, cancellationToken))
            {
                pending.Add(id);
                actions.Add(new(binary, inputs, outputs, state, signature, pair.AssemblyName, pair.Module.Configuration,
                    sources, references, framework, dependencies, manualTypes, runtimeConfiguration, symbols));
            }
        }
        foreach (var id in selectedIds)
        {
            await Visit(id);
        }
        return actions.ToArray();
    }

    private static SortedDictionary<string, ManagedProjectModel> DependencyClosure(ManagedProjectModel root,
        IReadOnlyDictionary<string, ManagedProjectModel> pairs)
    {
        var closure = new SortedDictionary<string, ManagedProjectModel>(StringComparer.Ordinal);
        void Visit(ManagedProjectModel pair)
        {
            if (!closure.TryAdd(pair.AssemblyName, pair))
            {
                return;
            }
            foreach (var reference in pair.References)
            {
                Visit(pairs[reference]);
            }
        }
        Visit(root);
        return closure;
    }

    private static string DependencyManifest(SortedDictionary<string, ManagedProjectModel> closure,
        IReadOnlyDictionary<string, ManagedProjectModel> pairs)
    {
        var target = closure.ToDictionary(pair => pair.Key + "/1.0.0", pair => (object)new
        {
            dependencies = pair.Value.References.ToDictionary(id => pairs[id].AssemblyName, _ => "1.0.0", StringComparer.Ordinal),
            runtime = new Dictionary<string, object>
            {
                [pair.Key + ".dll"] = new
                {
                    assemblyVersion = "1.0.0.0",
                    fileVersion = "1.0.0.0",
                },
            },
        }, StringComparer.Ordinal);
        return JsonSerializer.Serialize(new
        {
            runtimeTarget = new
            {
                name = ".NETCoreApp,Version=v11.0",
                signature = "",
            },
            compilationOptions = new
            {
            },
            targets = new Dictionary<string, object>
            {
                [".NETCoreApp,Version=v11.0"] = target,
            },
            libraries = closure.ToDictionary(pair => pair.Key + "/1.0.0", _ => new
            {
                type = "project",
                serviceable = false,
                sha512 = "",
            }, StringComparer.Ordinal),
        }, new JsonSerializerOptions
        {
            WriteIndented = true,
        }) + "\n";
    }

    public static async Task<string> ExecuteAsync(ManagedBuildAction action, CancellationToken cancellationToken)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(action.StatePath)!);
        Directory.CreateDirectory(Path.GetDirectoryName(action.Output)!);
        File.Delete(action.StatePath);
        foreach (var path in action.Outputs)
        {
            File.Delete(path);
        }
        try
        {
            var result = await ManagedCompiler.CompileAsync(action, cancellationToken);
            await File.WriteAllBytesAsync(action.Output, result.Assembly, cancellationToken);
            await File.WriteAllBytesAsync(Path.ChangeExtension(action.Output, ".pdb"), result.Pdb, cancellationToken);
            await File.WriteAllTextAsync(Path.ChangeExtension(action.Output, ".deps.json"), action.DependencyManifest, cancellationToken);
            if (action.RuntimeConfiguration is not null)
            {
                await File.WriteAllTextAsync(Path.ChangeExtension(action.Output, ".runtimeconfig.json"), action.RuntimeConfiguration, cancellationToken);
            }
            else
            {
                File.Delete(Path.ChangeExtension(action.Output, ".runtimeconfig.json"));
            }
            await ActionCache.SaveAsync(action.StatePath, action.Signature, action.Inputs, action.Outputs, cancellationToken);
            return result.Diagnostics;
        }
        catch
        {
            File.Delete(action.StatePath);
            foreach (var path in action.Outputs)
            {
                File.Delete(path);
            }
            throw;
        }
    }
}
