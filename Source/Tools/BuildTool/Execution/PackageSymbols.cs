using System.Text.Json;
using BuildTool.Installations;
using BuildTool.ProjectModel;

namespace BuildTool.Execution;

internal sealed record PackageSymbols(string Root, string Executable)
{
    public async Task<string> PublishAsync(string binaryRoot, string package, IEnumerable<string> packageFiles,
        IEnumerable<string> managedAssemblies, CancellationToken cancellationToken)
    {
        var staging = Path.Combine(Root, ".staging-" + Guid.NewGuid().ToString("N"));
        var symbolFiles = new List<string>();
        Directory.CreateDirectory(staging);
        try
        {
            async Task CopyPdbAsync(string binary)
            {
                var relative = Path.ChangeExtension(binary, ".pdb");
                var destination = Manifest.InputPath(staging, relative);
                Directory.CreateDirectory(Path.GetDirectoryName(destination)!);
                await using var input = File.OpenRead(Manifest.InputPath(binaryRoot, relative));
                await using var output = new FileStream(destination, FileMode.CreateNew);
                await input.CopyToAsync(output, cancellationToken);
                symbolFiles.Add(relative);
            }

            if (OperatingSystem.IsLinux())
            {
                var relative = Executable + ".debug";
                var debugFile = Manifest.InputPath(staging, relative);
                Directory.CreateDirectory(Path.GetDirectoryName(debugFile)!);
                await UnixInstallation.SplitDebugInfoAsync(Manifest.InputPath(package, Executable), debugFile, cancellationToken);
                symbolFiles.Add(relative);
            }
            else
            {
                await CopyPdbAsync(Executable);
            }
            foreach (var assembly in managedAssemblies)
            {
                await CopyPdbAsync(Path.GetRelativePath(binaryRoot, assembly));
            }

            // Include cooked assets and managed binaries so a script-only change also gets its own archive.
            var symbolHashes = await HashFilesAsync(staging, symbolFiles, cancellationToken);
            var manifest = JsonSerializer.Serialize(new
            {
                Package = await HashFilesAsync(package, packageFiles, cancellationToken),
                Symbols = symbolHashes,
            }, new JsonSerializerOptions
            {
                WriteIndented = true,
            });
            var id = ActionCache.Hash(manifest);
            var destination = Path.Combine(Root, id);
            if (Directory.Exists(destination))
            {
                var existing = await HashFilesAsync(destination, symbolFiles, cancellationToken);
                var original = await File.ReadAllTextAsync(Path.Combine(destination, "manifest.json"), cancellationToken);
                if (original != manifest || !existing.SequenceEqual(symbolHashes))
                {
                    throw new InvalidDataException($"Symbol archive does not match this build: {destination}");
                }
                return destination;
            }

            await File.WriteAllTextAsync(Path.Combine(staging, "manifest.json"), manifest, cancellationToken);
            cancellationToken.ThrowIfCancellationRequested();
            Directory.Move(staging, destination);
            return destination;
        }
        finally
        {
            if (Directory.Exists(staging))
            {
                Directory.Delete(staging, recursive: true);
            }
        }
    }

    private static async Task<Dictionary<string, string>> HashFilesAsync(string root, IEnumerable<string> files,
        CancellationToken cancellationToken)
    {
        var hashes = await ActionCache.SnapshotAsync(files.Select(path => Manifest.InputPath(root, path)), cancellationToken);
        return hashes.ToDictionary(pair => Path.GetRelativePath(root, pair.Key).Replace(Path.DirectorySeparatorChar, '/'),
            pair => pair.Value, StringComparer.Ordinal);
    }
}
