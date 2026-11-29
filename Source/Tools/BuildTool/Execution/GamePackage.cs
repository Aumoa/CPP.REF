using BuildTool.ProjectModel;

namespace BuildTool.Execution;

internal static class GamePackage
{
    public static async Task<int> WriteAsync(string binaryRoot, string destination, IEnumerable<string> files,
        CancellationToken cancellationToken, bool replaceExisting = true)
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
            if (!replaceExisting)
            {
                if (Directory.Exists(destination))
                {
                    Directory.Delete(destination, recursive: false);
                }
                await MoveAsync(temporary, destination, cancellationToken);
                return relativeFiles.Length;
            }
            var replacesPackage = Directory.Exists(destination);
            if (replacesPackage)
            {
                await MoveAsync(destination, previous, cancellationToken);
            }
            try
            {
                await MoveAsync(temporary, destination, cancellationToken);
            }
            catch
            {
                if (replacesPackage)
                {
                    await MoveAsync(previous, destination, CancellationToken.None);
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

    private static async Task MoveAsync(string source, string destination, CancellationToken cancellationToken)
    {
        for (var attempt = 0; ; ++attempt)
        {
            cancellationToken.ThrowIfCancellationRequested();
            try
            {
                Directory.Move(source, destination);
                return;
            }
            // Windows can keep a renamed or deleted path pending while the shell releases its handles.
            catch (IOException error) when (OperatingSystem.IsWindows() && attempt < 10 &&
                (error.HResult & 0xffff) is 5 or 32 or 33 && !Directory.Exists(destination))
            {
                await Task.Delay(100, cancellationToken);
            }
        }
    }
}
