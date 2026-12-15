using System.Diagnostics;
using System.Globalization;

namespace BuildTool.Execution;

internal sealed class BuildProgress(int total, TextWriter output)
{
    private readonly object m_outputLock = new();
    private readonly int m_counterWidth = total.ToString(CultureInfo.InvariantCulture).Length;
    private int m_completed;

    public int Total { get; } = total;

    public async Task RunAsync(string kind, string fileName, Func<Task<string>> run)
    {
        var elapsed = Stopwatch.StartNew();
        var diagnostics = "";
        var succeeded = false;
        try
        {
            diagnostics = await run();
            succeeded = true;
        }
        finally
        {
            elapsed.Stop();
            // Allocate completion numbers and write each diagnostic block under the same lock.
            lock (m_outputLock)
            {
                m_completed++;
                var completed = m_completed.ToString(CultureInfo.InvariantCulture).PadLeft(m_counterWidth);
                var seconds = elapsed.Elapsed.TotalSeconds.ToString("F2", CultureInfo.InvariantCulture);
                output.WriteLine($"[{completed}/{Total}] {kind} {fileName} ({seconds}s){(succeeded ? "" : " FAILED")}");
                if (!string.IsNullOrWhiteSpace(diagnostics))
                {
                    output.WriteLine(diagnostics.TrimEnd());
                }
            }
        }
    }
}
