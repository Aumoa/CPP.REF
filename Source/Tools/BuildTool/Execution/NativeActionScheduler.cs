namespace BuildTool.Execution;

internal sealed record NativeBuildAction(string Output, IReadOnlyList<string> Inputs, Func<CancellationToken, Task> Execute);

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
        var completed = 0;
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
                    running.Add((RunAsync(index), index));
                }
                if (running.Count == 0)
                {
                    throw new InvalidOperationException("Native build actions contain a dependency cycle.");
                }

                var finished = await Task.WhenAny(running.Select(action => action.Completion));
                var position = running.FindIndex(action => ReferenceEquals(action.Completion, finished));
                var producer = running[position].Action;
                await finished;
                running.RemoveAt(position);
                ++completed;
                foreach (var consumer in consumers[producer])
                {
                    if (--remainingInputs[consumer] == 0)
                    {
                        // Prefer newly unblocked outputs over unrelated, not-yet-started compilations.
                        ready.AddFirst(consumer);
                    }
                }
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
                // Preserve the original failure after all running actions have stopped.
            }
            throw;
        }
    }
}
