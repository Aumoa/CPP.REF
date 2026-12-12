using System.Text;
using BuildTool.Rules;
using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.CSharp;
using Microsoft.CodeAnalysis.Emit;
using Microsoft.CodeAnalysis.Text;

namespace BuildTool.Execution;

internal static class ManagedCompiler
{
    public static string[] Symbols(BuildConfiguration configuration, TargetType targetType) => new[]
    {
        "TRACE", "NET", "NET11_0", "NETCOREAPP", "NETCOREAPP1_0_OR_GREATER", "NETCOREAPP1_1_OR_GREATER",
        "NETCOREAPP2_0_OR_GREATER", "NETCOREAPP2_1_OR_GREATER", "NETCOREAPP2_2_OR_GREATER",
        "NETCOREAPP3_0_OR_GREATER", "NETCOREAPP3_1_OR_GREATER",
    }.Concat(Enumerable.Range(5, 7).Select(version => $"NET{version}_0_OR_GREATER"))
        .Concat(targetType == TargetType.Server ? ["LIBE_SERVER"] : Array.Empty<string>())
        .Concat(configuration == BuildConfiguration.Debug ? ["DEBUG"] : Array.Empty<string>()).ToArray();

    public static async Task<(byte[] Assembly, byte[] Pdb, string Diagnostics)> CompileAsync(ManagedBuildAction action,
        CancellationToken cancellationToken)
    {
        var parse = new CSharpParseOptions(LanguageVersion.CSharp13, preprocessorSymbols: action.Symbols);
        var trees = new SyntaxTree[action.Sources.Length];
        await Parallel.ForEachAsync(Enumerable.Range(0, action.Sources.Length), new ParallelOptions
        {
            MaxDegreeOfParallelism = Math.Max(1, Math.Min(Environment.ProcessorCount, 8)),
            CancellationToken = cancellationToken,
        }, async (index, token) =>
        {
            var path = action.Sources[index];
            var bytes = await File.ReadAllBytesAsync(path, token);
            using var stream = new MemoryStream(bytes, writable: false);
            // Hash the original bytes, including an optional BOM, so debugger source checksums match the file.
            var text = SourceText.From(stream, Encoding.UTF8, SourceHashAlgorithm.Sha256);
            trees[index] = CSharpSyntaxTree.ParseText(text, parse, path, token);
        });

        // Do CPU-bound metadata loading and emit off the scheduler thread so other ready actions can start.
        return await Task.Run(() =>
        {
            var references = action.Framework.References.AddRange(action.References.Select(path =>
                (MetadataReference)MetadataReference.CreateFromFile(path)));
            var options = new CSharpCompilationOptions(OutputKind.DynamicallyLinkedLibrary,
                optimizationLevel: action.Configuration == BuildConfiguration.Debug ? OptimizationLevel.Debug : OptimizationLevel.Release,
                nullableContextOptions: NullableContextOptions.Enable, allowUnsafe: true, deterministic: true, concurrentBuild: true,
                metadataImportOptions: MetadataImportOptions.All);
            var compilation = CSharpCompilation.Create(action.AssemblyName, trees, references, options);

            foreach (var name in action.ManualTypes)
            {
                var type = compilation.GetTypeByMetadataName(name);
                if (type is null || !SymbolEqualityComparer.Default.Equals(type.ContainingAssembly, compilation.Assembly) &&
                    !action.Framework.References.Any(reference => SymbolEqualityComparer.Default.Equals(
                        type.ContainingAssembly, compilation.GetAssemblyOrModuleSymbol(reference))))
                {
                    throw new InvalidOperationException($"Manual binding type {name} was not found in provider {action.AssemblyName} or the target framework.");
                }
            }

            compilation = ManagedSceneSchemas.Generate(compilation, parse);
            using var assembly = new MemoryStream();
            using var pdb = new MemoryStream();
            var result = compilation.Emit(assembly, pdb,
                options: new EmitOptions(debugInformationFormat: DebugInformationFormat.PortablePdb, pdbFilePath: Path.ChangeExtension(action.Output, ".pdb")),
                cancellationToken: cancellationToken);
            var diagnostics = string.Join(Environment.NewLine, result.Diagnostics
                .Where(diagnostic => diagnostic.Severity is DiagnosticSeverity.Error or DiagnosticSeverity.Warning)
                .OrderBy(diagnostic => diagnostic.Location.GetLineSpan().Path, StringComparer.Ordinal)
                .ThenBy(diagnostic => diagnostic.Location.SourceSpan.Start).ThenBy(diagnostic => diagnostic.Id, StringComparer.Ordinal));
            if (!result.Success)
            {
                throw new InvalidOperationException($"Managed compilation failed ({action.AssemblyName}):{Environment.NewLine}{diagnostics}");
            }
            cancellationToken.ThrowIfCancellationRequested();
            return (assembly.ToArray(), pdb.ToArray(), diagnostics);
        }, cancellationToken);
    }
}
