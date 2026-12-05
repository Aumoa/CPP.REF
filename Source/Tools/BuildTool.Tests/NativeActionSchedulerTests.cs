using BuildTool.Execution;
using Xunit;

namespace BuildTool.Tests;

public sealed class NativeActionSchedulerTests
{
    [Fact]
    public async Task ManagedConsumersStartBeforeUnrelatedShaderAndNativeWorkCompletes()
    {
        using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(10));
        var shaderStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        var managedFinished = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        var nativeFinished = false;
        NativeBuildAction[] actions =
        [
            new("Core.dll", [], async token =>
            {
                await shaderStarted.Task.WaitAsync(token);
            }),
            new("Shader.h", [], async token =>
            {
                shaderStarted.SetResult();
                await managedFinished.Task.WaitAsync(token);
            }),
            new("Game.dll", ["Core.dll"], token =>
            {
                Assert.False(nativeFinished);
                managedFinished.SetResult();
                return Task.CompletedTask;
            }),
            new("native.obj", ["Shader.h"], token =>
            {
                Assert.True(managedFinished.Task.IsCompletedSuccessfully);
                nativeFinished = true;
                return Task.CompletedTask;
            }),
        ];
        await NativeActionScheduler.ExecuteAsync(actions, 2, timeout.Token);
        Assert.True(nativeFinished);
    }

    [Fact]
    public async Task ArchivesOverlapUnrelatedCompilationAndLinkWaitsForAllInputs()
    {
        using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(10));
        var slowStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        var archiveFinished = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        var slowFinished = false;
        var secondArchiveFinished = false;
        var linked = false;
        NativeBuildAction[] actions =
        [
            new("fast.obj", [], async token =>
            {
                await slowStarted.Task.WaitAsync(token);
            }),
            new("slow.obj", [], async token =>
            {
                slowStarted.SetResult();
                // A compile-all barrier would deadlock this test until its timeout.
                await archiveFinished.Task.WaitAsync(token);
                slowFinished = true;
            }),
            new("fast.lib", ["fast.obj", "cached.obj"], token =>
            {
                Assert.False(slowFinished);
                archiveFinished.SetResult();
                return Task.CompletedTask;
            }),
            new("slow.lib", ["slow.obj"], token =>
            {
                Assert.True(slowFinished);
                secondArchiveFinished = true;
                return Task.CompletedTask;
            }),
            new("app.exe", ["fast.lib", "slow.lib", "cached.lib"], token =>
            {
                Assert.True(archiveFinished.Task.IsCompletedSuccessfully);
                Assert.True(secondArchiveFinished);
                linked = true;
                return Task.CompletedTask;
            }),
        ];

        await NativeActionScheduler.ExecuteAsync(actions, 2, timeout.Token);
        Assert.True(linked);
    }

    [Fact]
    public async Task ReadyOutputsRunBeforeQueuedCompilationsWithOneJob()
    {
        var order = new List<string>();
        NativeBuildAction Action(string name, params string[] inputs) => new(name, inputs, token =>
        {
            order.Add(name);
            return Task.CompletedTask;
        });
        await NativeActionScheduler.ExecuteAsync(
        [
            Action("cached.lib", "cached.obj"),
            Action("first.obj"), Action("unrelated.obj"), Action("first.lib", "first.obj"),
        ], 1, CancellationToken.None);
        Assert.Equal(new[]
        {
            "cached.lib", "first.obj", "first.lib", "unrelated.obj",
        }, order);
    }

    [Fact]
    public async Task ActionsShareOneParallelismLimit()
    {
        using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(10));
        var full = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        var release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        var active = 0;
        var completed = 0;
        var actions = Enumerable.Range(0, 8).Select(index => new NativeBuildAction(index.ToString(), [], async token =>
        {
            var count = Interlocked.Increment(ref active);
            Assert.InRange(count, 1, 2);
            if (count == 2)
            {
                full.TrySetResult();
            }
            await release.Task.WaitAsync(token);
            Interlocked.Decrement(ref active);
            Interlocked.Increment(ref completed);
        })).ToArray();
        var execution = NativeActionScheduler.ExecuteAsync(actions, 2, timeout.Token);
        await full.Task.WaitAsync(timeout.Token);
        Assert.Equal(2, Volatile.Read(ref active));
        release.SetResult();
        await execution;
        Assert.Equal(8, completed);
    }

    [Fact]
    public async Task FailuresLeaveRunningAndQueuedIndependentActionsEligible()
    {
        using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(10));
        var runningStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        var queuedStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        var linked = false;
        var compileFailure = new InvalidOperationException("compile failed");
        var linkFailure = new InvalidOperationException("link failed");
        var unexpectedActions = new List<string>();
        NativeBuildAction BlockedAction(string output, params string[] inputs) => new(output, inputs, token =>
        {
            unexpectedActions.Add(output);
            return Task.CompletedTask;
        });

        var thrown = await Assert.ThrowsAsync<NativeBuildFailedException>(() => NativeActionScheduler.ExecuteAsync(
        [
            new("broken.obj", [], async token =>
            {
                await runningStarted.Task.WaitAsync(token);
                throw compileFailure;
            }),
            new("running.obj", [], async token =>
            {
                runningStarted.SetResult();
                await queuedStarted.Task.WaitAsync(token);
            }),
            new("queued.obj", [], token =>
            {
                queuedStarted.SetResult();
                return Task.CompletedTask;
            }),
            new("bad-link.lib", ["queued.obj"], token => throw linkFailure),
            new("independent.lib", ["queued.obj", "running.obj", "cached.obj"], token =>
            {
                linked = true;
                return Task.CompletedTask;
            }),
            BlockedAction("broken.lib", "broken.obj", "running.obj"),
            BlockedAction("broken.exe", "broken.lib", "independent.lib"),
        ], 2, timeout.Token));
        Assert.Equal(new[] { compileFailure, linkFailure }, thrown.InnerExceptions);
        Assert.Equal(2, thrown.Skipped);
        Assert.True(linked);
        Assert.Empty(unexpectedActions);
    }

    [Fact]
    public async Task CancellationStopsRunningActionsAndLeavesConsumersUnstarted()
    {
        using var cancellation = new CancellationTokenSource();
        var started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        var consumerStarted = false;
        var execution = NativeActionScheduler.ExecuteAsync(
        [
            new("input.obj", [], async token =>
            {
                started.SetResult();
                await Task.Delay(Timeout.Infinite, token);
            }),
            new("output.lib", ["input.obj"], token =>
            {
                consumerStarted = true;
                return Task.CompletedTask;
            }),
        ], 1, cancellation.Token);
        await started.Task.WaitAsync(TimeSpan.FromSeconds(10));
        cancellation.Cancel();
        await Assert.ThrowsAnyAsync<OperationCanceledException>(() => execution.WaitAsync(TimeSpan.FromSeconds(10)));
        Assert.False(consumerStarted);
    }
}
