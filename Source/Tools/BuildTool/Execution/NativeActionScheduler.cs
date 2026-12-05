namespace BuildTool.Execution;

internal sealed record NativeBuildAction(string Output, IReadOnlyList<string> Inputs, Func<CancellationToken, Task> Execute);

internal sealed class NativeBuildFailedException(IReadOnlyList<Exception> failures, int skipped)
    : AggregateException("Build actions failed.", failures)
{
    public int Skipped { get; } = skipped;
}

internal static class NativeActionScheduler
{
    public static async Task ExecuteAsync(IReadOnlyList<NativeBuildAction> actions, int jobs, CancellationToken cancellationToken)
    {
        ArgumentOutOfRangeException.ThrowIfLessThan(jobs, 1);
        var producers = actions.Select((action, index) => (action.Output, Index: index))
            .ToDictionary(value => value.Output, value => value.Index, StringComparer.Ordinal);
        var remainingInputs = new int[actions.Count];
        var consumers = Enumerable.Range(0, actions.Count).Select(_ => new List<int>()).ToArray();
        var ready = new LinkedList<int>();
        for (var index = 0; index < actions.Count; ++index)
        {
            foreach (var input in actions[index].Inputs.Distinct(StringComparer.Ordinal))
            {
                if (producers.TryGetValue(input, out var producer))
                {
                    ++remainingInputs[index];
                    consumers[producer].Add(index);
                }
            }
            if (remainingInputs[index] == 0)
            {
                ready.AddLast(index);
            }
        }

        using var cancellation = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
        var running = new List<(Task Completion, int Action)>();
        var failures = new List<Exception>();
        var blocked = new bool[actions.Count];
        var completed = 0;
        var skipped = 0;

        void FinishAction(int index, bool failed)
        {
            ++completed;
            foreach (var consumer in consumers[index])
            {
                blocked[consumer] |= failed;
                if (--remainingInputs[consumer] == 0)
                {
                    // Prefer newly unblocked outputs over unrelated, not-yet-started compilations.
                    ready.AddFirst(consumer);
                }
            }
        }

        // Wrap delegates so even synchronous exceptions become tracked tasks.
        async Task RunAsync(int index)
        {
            cancellation.Token.ThrowIfCancellationRequested();
            await actions[index].Execute(cancellation.Token);
        }

        try
        {
            while (completed < actions.Count)
            {
                cancellation.Token.ThrowIfCancellationRequested();
                while (running.Count < jobs && ready.First is not null)
                {
                    var index = ready.First.Value;
                    ready.RemoveFirst();
                    if (blocked[index])
                    {
                        ++skipped;
                        FinishAction(index, failed: true);
                        continue;
                    }

                    running.Add((RunAsync(index), index));
                }
                if (completed == actions.Count)
                {
                    break;
                }
                if (running.Count == 0)
                {
                    throw new InvalidOperationException("Native build actions contain a dependency cycle.");
                }

                var finished = await Task.WhenAny(running.Select(action => action.Completion)).WaitAsync(cancellation.Token);
                var position = running.FindIndex(action => ReferenceEquals(action.Completion, finished));
                var producer = running[position].Action;
                var failed = false;
                try
                {
                    await finished;
                }
                catch (Exception exception) when (!cancellationToken.IsCancellationRequested)
                {
                    failures.Add(exception);
                    failed = true;
                }
                running.RemoveAt(position);
                FinishAction(producer, failed);
            }
        }
        catch
        {
            await cancellation.CancelAsync();
            try
            {
                await Task.WhenAll(running.Select(action => action.Completion));
            }
            catch
            {
                // Preserve the scheduler error or caller cancellation after running actions stop.
            }
            cancellationToken.ThrowIfCancellationRequested();
            throw;
        }

        cancellationToken.ThrowIfCancellationRequested();
        if (failures.Count != 0)
        {
            throw new NativeBuildFailedException(failures, skipped);
        }
    }
}
