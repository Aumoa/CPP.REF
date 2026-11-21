using System.Diagnostics;

namespace BuildTool.Execution;

internal sealed record NativeCommand(string Executable, string[] Arguments, string WorkingDirectory,
    IReadOnlyDictionary<string, string> Environment, bool Utf8Output = false)
{
    private static readonly string[] InheritedEnvironment =
    [
        "PATH", "SystemRoot", "WINDIR", "SystemDrive", "TEMP", "TMP", "TMPDIR", "HOME", "USERPROFILE",
        "LANG", "LC_ALL", "LC_CTYPE", "TZ", "SOURCE_DATE_EPOCH",
    ];

    public static Dictionary<string, string> EffectiveEnvironment(IReadOnlyDictionary<string, string> overrides)
    {
        var values = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        foreach (var name in InheritedEnvironment)
        {
            if (System.Environment.GetEnvironmentVariable(name) is { } value)
            {
                values[name] = value;
            }
        }

        foreach (var (name, value) in overrides)
        {
            values[name] = value;
        }

        return values;
    }

    public async Task<string> RunAsync(CancellationToken cancellationToken)
    {
        var start = new ProcessStartInfo(Executable)
        {
            WorkingDirectory = WorkingDirectory,
            UseShellExecute = false,
            RedirectStandardOutput = true,
            RedirectStandardError = true,
            CreateNoWindow = true,
        };
        if (Utf8Output)
        {
            start.StandardOutputEncoding = System.Text.Encoding.UTF8;
            start.StandardErrorEncoding = System.Text.Encoding.UTF8;
        }
        else if (OperatingSystem.IsWindows())
        {
            System.Text.Encoding.RegisterProvider(System.Text.CodePagesEncodingProvider.Instance);
            var encoding = System.Text.Encoding.GetEncoding(System.Globalization.CultureInfo.CurrentCulture.TextInfo.ANSICodePage);
            start.StandardOutputEncoding = encoding;
            start.StandardErrorEncoding = encoding;
        }

        start.Environment.Clear();
        foreach (var (name, value) in EffectiveEnvironment(Environment))
        {
            start.Environment[name] = value;
        }

        foreach (var argument in Arguments)
        {
            start.ArgumentList.Add(argument);
        }

        using var process = new Process
        {
            StartInfo = start,
        };
        cancellationToken.ThrowIfCancellationRequested();
        process.Start();
        var stdout = process.StandardOutput.ReadToEndAsync();
        var stderr = process.StandardError.ReadToEndAsync();
        try
        {
            await process.WaitForExitAsync(cancellationToken);
        }
        catch (OperationCanceledException)
        {
            if (!process.HasExited)
            {
                try
                {
                    process.Kill(entireProcessTree: true);
                }
                catch (InvalidOperationException) when (process.HasExited)
                {
                }
            }

            await process.WaitForExitAsync(CancellationToken.None);
            await Task.WhenAll(stdout, stderr);
            throw;
        }

        var output = await stdout + await stderr;
        if (process.ExitCode != 0)
        {
            throw new InvalidOperationException($"{Executable} failed ({process.ExitCode}):\n{output}");
        }

        return output;
    }
}
