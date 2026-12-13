using BuildTool.ProjectModel;

namespace BuildTool.Execution;

internal static class GamePackage
{
    public static async Task<(int Count, string? Symbols)> WriteAsync(string binaryRoot, string destination, IEnumerable<string> files,
        CancellationToken cancellationToken, bool replaceExisting = true, ArchiveSchemaCatalog? schemas = null,
        IEnumerable<string>? managedAssemblies = null, PackageSymbols? symbols = null)
    {
        var relativeFiles = files.Select(source => Path.GetRelativePath(binaryRoot, source))
            .Distinct(StringComparer.Ordinal).Order(StringComparer.Ordinal).ToArray();
        var managedSchemas = new Lazy<Dictionary<string, libe.ArchiveLayout>>(() =>
            ManagedSceneSchemas.Read(managedAssemblies ?? []));
        var temporary = destination + ".staging-" + Guid.NewGuid().ToString("N");
        var previous = destination + ".previous-" + Guid.NewGuid().ToString("N");
        Directory.CreateDirectory(temporary);
        try
        {
            foreach (var relative in relativeFiles)
            {
                cancellationToken.ThrowIfCancellationRequested();
                var source = Manifest.InputPath(binaryRoot, relative);
                var output = Manifest.InputPath(temporary, relative);
                Directory.CreateDirectory(Path.GetDirectoryName(output)!);
                var metadataPath = source + ".meta";
                string? documentType = null;
                // Without target schemas the inputs are finished artifacts, including signed app bundles.
                if (schemas is not null && source.EndsWith(".libeasset", StringComparison.OrdinalIgnoreCase) && File.Exists(metadataPath))
                {
                    var metadata = new YamlDotNet.RepresentationModel.YamlStream();
                    using var reader = File.OpenText(metadataPath);
                    metadata.Load(reader);
                    if (metadata.Documents.Count == 1 &&
                        metadata.Documents[0].RootNode is YamlDotNet.RepresentationModel.YamlMappingNode mapping &&
                        mapping.Children.TryGetValue(new YamlDotNet.RepresentationModel.YamlScalarNode("type"), out var type) &&
                        type is YamlDotNet.RepresentationModel.YamlScalarNode scalar &&
                        scalar.Value is "Scene" or "Material")
                    {
                        documentType = scalar.Value;
                    }
                }
                if (documentType is not null)
                {
                    await File.WriteAllBytesAsync(output, BinaryAssetDocument.Compile(source, documentType,
                        schemas!, guid =>
                        {
                            var shader = relativeFiles.Single(path => Path.GetFileName(path) == guid + ".bin");
                            return File.ReadAllBytes(Manifest.InputPath(binaryRoot, shader));
                        }, documentType == "Scene" ? managedSchemas.Value : null), cancellationToken);
                }
                else
                {
                    await using var input = File.OpenRead(source);
                    await using var file = new FileStream(output, FileMode.CreateNew);
                    await input.CopyToAsync(file, cancellationToken);
                }
                if (!OperatingSystem.IsWindows())
                {
                    File.SetUnixFileMode(output, File.GetUnixFileMode(source));
                }
            }

            // Archive symbols first so a failed extraction never replaces the last deployable package.
            var archive = symbols is null ? null : await symbols.PublishAsync(binaryRoot, temporary,
                relativeFiles, managedAssemblies ?? [], cancellationToken);
            cancellationToken.ThrowIfCancellationRequested();
            // Once publication starts, finish the rename or restore the previous package.
            if (!replaceExisting)
            {
                if (Directory.Exists(destination))
                {
                    Directory.Delete(destination, recursive: false);
                }
                await MoveAsync(temporary, destination);
                return (relativeFiles.Length, archive);
            }
            var replacesPackage = Directory.Exists(destination);
            if (replacesPackage)
            {
                await MoveAsync(destination, previous);
            }
            try
            {
                await MoveAsync(temporary, destination);
            }
            catch
            {
                if (replacesPackage)
                {
                    await MoveAsync(previous, destination);
                }
                throw;
            }
            if (replacesPackage)
            {
                Directory.Delete(previous, recursive: true);
            }
            return (relativeFiles.Length, archive);
        }
        finally
        {
            if (Directory.Exists(temporary))
            {
                Directory.Delete(temporary, recursive: true);
            }
        }
    }

    private static async Task MoveAsync(string source, string destination)
    {
        for (var attempt = 0; ; ++attempt)
        {
            try
            {
                Directory.Move(source, destination);
                return;
            }
            // Windows can keep a renamed or deleted path pending while the shell releases its handles.
            catch (IOException error) when (OperatingSystem.IsWindows() && attempt < 10 &&
                (error.HResult & 0xffff) is 5 or 32 or 33 && !Directory.Exists(destination))
            {
                await Task.Delay(100);
            }
        }
    }
}
