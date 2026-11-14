using BuildTool.Execution;
using Xunit;

namespace BuildTool.Tests;

public sealed class BuildProgressTests
{
    [Fact]
    public async Task ParallelActionsReportCompletionOrderWithTheirDiagnostics()
    {
        using var output = new StringWriter();
        var progress = new BuildProgress(2, output);
        var releaseFirst = new TaskCompletionSource<string>(TaskCreationOptions.RunContinuationsAsynchronously);
        var first = progress.RunAsync("Compile", "First.cpp", () => releaseFirst.Task);
        await progress.RunAsync("Compile", "Second.cpp", () => Task.FromResult("second warning"));
        releaseFirst.SetResult("first warning");
        await first;

        var lines = output.ToString().Split(Environment.NewLine, StringSplitOptions.RemoveEmptyEntries);
        Assert.Equal(4, lines.Length);
        Assert.Matches(@"^\[1/2\] Compile Second.cpp \(\d+\.\d{2}s\)$", lines[0]);
        Assert.Equal("second warning", lines[1]);
        Assert.Matches(@"^\[2/2\] Compile First.cpp \(\d+\.\d{2}s\)$", lines[2]);
        Assert.Equal("first warning", lines[3]);
    }

    [Fact]
    public async Task FailedActionsReportElapsedTimeAndPropagateTheFailure()
    {
        using var output = new StringWriter();
        var progress = new BuildProgress(1, output);
        var failure = new InvalidOperationException("link failed");
        var thrown = await Assert.ThrowsAsync<InvalidOperationException>(() =>
            progress.RunAsync("Link", "Example.lib", () => Task.FromException<string>(failure)));

        Assert.Same(failure, thrown);
        Assert.Matches(@"\[1/1\] Link Example.lib \(\d+\.\d{2}s\) FAILED", output.ToString());
    }
}
