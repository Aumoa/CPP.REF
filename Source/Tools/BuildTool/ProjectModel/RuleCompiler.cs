using System.Collections.Immutable;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Runtime.Loader;
using System.Text;
using BuildTool.Rules;
using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.CSharp;
using Microsoft.CodeAnalysis.Emit;
using Microsoft.CodeAnalysis.Text;

namespace BuildTool.ProjectModel;

internal sealed record CompiledModuleRule(string FilePath, Type Type);

internal static class RuleCompiler
{
    public static async Task<CompiledRuleAssembly> LoadAsync(
        ImmutableArray<string> sources, CancellationToken cancellationToken = default)
    {
        var images = await CompileAsync(sources, cancellationToken);
        var context = new RuleLoadContext();
        try
        {
            using var assemblyStream = new MemoryStream(images.Assembly, writable: false);
            using var pdbStream = new MemoryStream(images.Pdb, writable: false);
            var assembly = context.LoadFromStream(assemblyStream, pdbStream);
            var rules = BindRules(assembly, sources, cancellationToken);
            return new(context, rules);
        }
        catch
        {
            context.Unload();
            throw;
        }
    }

    private static ImmutableArray<CompiledModuleRule> BindRules(
        Assembly assembly, ImmutableArray<string> sources, CancellationToken cancellationToken)
    {
        var types = assembly.GetTypes()
            .Where(type => !type.IsAbstract && typeof(ModuleRules).IsAssignableFrom(type))
            .OrderBy(type => type.FullName, StringComparer.Ordinal)
            .ToArray();
        var rules = ImmutableArray.CreateBuilder<CompiledModuleRule>();
        foreach (var source in sources)
        {
            cancellationToken.ThrowIfCancellationRequested();
            var thirdParty = source.EndsWith(".ThirdParty.cs", StringComparison.Ordinal);
            var suffix = thirdParty ? ".ThirdParty.cs" : ".Module.cs";
            var name = Path.GetFileName(source)[..^suffix.Length];
            var candidates = types.Where(type => type.Name == name).ToArray();
            if (candidates.Length != 1)
            {
                throw new InvalidOperationException($"Rule file {source} requires exactly one concrete ModuleRules type named '{name}'; found {candidates.Length}.");
            }

            var type = candidates[0];
            if (typeof(ThirdPartyRules).IsAssignableFrom(type) != thirdParty)
            {
                throw new InvalidOperationException($"Rule file {source} must use the matching rule base type.");
            }
            if (!type.IsVisible || type.ContainsGenericParameters || type.GetConstructor(Type.EmptyTypes) is null)
            {
                throw new InvalidOperationException($"Rule type '{type.FullName}' must be public, non-generic, and have a public parameterless constructor.");
            }

            rules.Add(new(source, type));
        }

        if (rules.Select(rule => rule.Type).Distinct().Count() != types.Length ||
            rules.Select(rule => rule.Type).Distinct().Count() != rules.Count)
        {
            throw new InvalidOperationException("Each concrete rule type must correspond to one matching *.Module.cs or *.ThirdParty.cs file; use unique rule class names within the project.");
        }

        return rules.ToImmutable();
    }

    private static async Task<(byte[] Assembly, byte[] Pdb)> CompileAsync(
        ImmutableArray<string> sources, CancellationToken cancellationToken)
    {
        cancellationToken.ThrowIfCancellationRequested();
        var symbols = new[]
        {
            "TRACE", "NET", "NET11_0", "NETCOREAPP",
            "NETCOREAPP1_0_OR_GREATER", "NETCOREAPP1_1_OR_GREATER",
            "NETCOREAPP2_0_OR_GREATER", "NETCOREAPP2_1_OR_GREATER", "NETCOREAPP2_2_OR_GREATER",
            "NETCOREAPP3_0_OR_GREATER", "NETCOREAPP3_1_OR_GREATER",
        }.Concat(Enumerable.Range(5, 7).Select(version => $"NET{version}_0_OR_GREATER"));
        var parseOptions = new CSharpParseOptions(LanguageVersion.CSharp13, preprocessorSymbols: symbols);
        var trees = new SyntaxTree[sources.Length + 1];
        var parallelOptions = new ParallelOptions
        {
            MaxDegreeOfParallelism = Math.Max(1, Environment.ProcessorCount),
            CancellationToken = cancellationToken,
        };

        await Parallel.ForEachAsync(Enumerable.Range(0, sources.Length), parallelOptions, async (index, token) =>
        {
            var path = sources[index];
            if (!File.Exists(path))
            {
                throw new InvalidOperationException($"Missing rules file: {path}");
            }

            var content = await File.ReadAllTextAsync(path, Encoding.UTF8, token);
            trees[index] = CSharpSyntaxTree.ParseText(
                SourceText.From(content, Encoding.UTF8, SourceHashAlgorithm.Sha256),
                parseOptions, path, token);
        });

        // Preserve the framework imports previously supplied by Microsoft.NET.Sdk.
        trees[^1] = CSharpSyntaxTree.ParseText("""
            global using global::System;
            global using global::System.Collections.Generic;
            global using global::System.IO;
            global using global::System.Linq;
            global using global::System.Net.Http;
            global using global::System.Threading;
            global using global::System.Threading.Tasks;
            """, parseOptions, "BuildTool.GlobalUsings.g.cs", Encoding.UTF8, cancellationToken);

        // Emit is CPU-bound. Roslyn can process method bodies concurrently inside this work item.
        return await Task.Run(() =>
        {
            var options = new CSharpCompilationOptions(
                OutputKind.DynamicallyLinkedLibrary,
                optimizationLevel: OptimizationLevel.Release,
                nullableContextOptions: NullableContextOptions.Enable,
                concurrentBuild: true,
                deterministic: true);
            var compilation = CSharpCompilation.Create("LibeProjectRules", trees, References.Value, options);
            using var assemblyStream = new MemoryStream();
            using var pdbStream = new MemoryStream();
            var result = compilation.Emit(assemblyStream, pdbStream,
                options: new EmitOptions(debugInformationFormat: DebugInformationFormat.PortablePdb),
                cancellationToken: cancellationToken);
            cancellationToken.ThrowIfCancellationRequested();

            var diagnostics = result.Diagnostics
                .Where(diagnostic => diagnostic.Severity is DiagnosticSeverity.Error or DiagnosticSeverity.Warning)
                .OrderBy(diagnostic => diagnostic.Location.GetLineSpan().Path, StringComparer.Ordinal)
                .ThenBy(diagnostic => diagnostic.Location.SourceSpan.Start)
                .ThenBy(diagnostic => diagnostic.Id, StringComparer.Ordinal)
                .Select(diagnostic => diagnostic.ToString())
                .ToArray();
            if (!result.Success)
            {
                throw new InvalidOperationException("Module rule compilation failed:" + Environment.NewLine +
                    string.Join(Environment.NewLine, diagnostics));
            }

            foreach (var diagnostic in diagnostics)
            {
                Console.Error.WriteLine(diagnostic);
            }

            return (assemblyStream.ToArray(), pdbStream.ToArray());
        }, cancellationToken);
    }

    private static readonly Lazy<ImmutableArray<MetadataReference>> References = new(() =>
    {
        // Rules execute on this host. Reference its trusted framework assemblies, not arbitrary loaded dependencies.
        var trustedPaths = (AppContext.GetData("TRUSTED_PLATFORM_ASSEMBLIES") as string)
            ?? throw new InvalidOperationException("Rules compilation requires a framework-dependent .NET host.");
        var runtimeDirectory = Path.TrimEndingDirectorySeparator(RuntimeEnvironment.GetRuntimeDirectory());
        var comparison = OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal;
        return trustedPaths.Split(Path.PathSeparator)
            .Where(path => string.Equals(Path.GetDirectoryName(path), runtimeDirectory, comparison))
            .Append(typeof(ModuleRules).Assembly.Location)
            .Distinct(StringComparer.Ordinal)
            .Order(StringComparer.Ordinal)
            .Select(path => (MetadataReference)MetadataReference.CreateFromFile(path))
            .ToImmutableArray();
    });

    private sealed class RuleLoadContext() : AssemblyLoadContext(isCollectible: true)
    {
        protected override Assembly? Load(AssemblyName assemblyName)
        {
            var api = typeof(ModuleRules).Assembly;
            return assemblyName.Name == api.GetName().Name ? api : null;
        }
    }
}
