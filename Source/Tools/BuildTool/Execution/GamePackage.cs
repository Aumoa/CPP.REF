using BuildTool.ProjectModel;

namespace BuildTool.Execution;

internal static class GamePackage
{
    public static async Task<int> WriteAsync(string binaryRoot, string destination, IEnumerable<string> files,
        CancellationToken cancellationToken)
    {
        var relativeFiles = files.Select(source => Path.GetRelativePath(binaryRoot, source))
            .Distinct(StringComparer.Ordinal).Order(StringComparer.Ordinal).ToArray();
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
                await using (var input = File.OpenRead(source))
                {
                    await using var file = new FileStream(output, FileMode.CreateNew);
                    await input.CopyToAsync(file, cancellationToken);
                }
                if (!OperatingSystem.IsWindows())
                {
                    File.SetUnixFileMode(output, File.GetUnixFileMode(source));
                }
            }

            cancellationToken.ThrowIfCancellationRequested();
            var replacesPackage = Directory.Exists(destination);
            if (replacesPackage)
            {
                Directory.Move(destination, previous);
            }
            try
            {
                Directory.Move(temporary, destination);
            }
            catch
            {
                if (replacesPackage)
                {
                    Directory.Move(previous, destination);
                }
                throw;
            }
            if (replacesPackage)
            {
                Directory.Delete(previous, recursive: true);
            }
            return relativeFiles.Length;
        }
        finally
        {
            if (Directory.Exists(temporary))
            {
                Directory.Delete(temporary, recursive: true);
            }
        }
    }
}
