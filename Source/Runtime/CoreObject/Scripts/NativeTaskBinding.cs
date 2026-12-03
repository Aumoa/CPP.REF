namespace libe;

// Used by generated wrappers to decode a completion on the binding session's owner thread.
public delegate T NativeTaskDecoder<T>(NativeObjectRuntime runtime, ReadOnlySpan<uint> result);

public sealed unsafe partial class NativeObjectRuntime
{
    private const int TaskPending = 3;
    private const int TaskCanceled = 4;
    private readonly List<PendingTask> m_tasks = new();

    internal Task<T> InvokeTask<T>(NativeBindingHandle receiver, NativeFunction function, Span<uint> arguments,
        int cancellationOffset, CancellationToken token, int resultWords, NativeTaskDecoder<T> decode)
    {
        lock (s_gate)
        {
            RequireOwner();
            TaskCancellation? cancellation = null;
            nint handle = 0;
            try
            {
                if (cancellationOffset >= 0)
                {
                    if (token.CanBeCanceled)
                    {
                        cancellation = new TaskCancellation(this);
                        cancellation.Register(token);
                    }
                    BindingValue.Write(arguments[cancellationOffset..], cancellation?.Handle ?? 0);
                }

                Span<uint> output = stackalloc uint[2];
                InvokeMethodLocked(receiver, function, arguments, output);
                handle = BindingValue.Read<nint>(output);
                var outcome = ReadTask(handle, resultWords, decode);
                if (outcome.State != TaskReadState.Pending)
                {
                    return outcome.AsTask(token);
                }

                var operation = new PendingTask<T>(handle, cancellation, token, resultWords, decode);
                m_tasks.Add(operation);
                handle = 0;
                cancellation = null;
                return operation.Task;
            }
            finally
            {
                cancellation?.Dispose();
                if (handle != 0)
                {
                    m_api.Release(handle);
                }
            }
        }
    }

    private TaskOutcome<T> ReadTask<T>(nint handle, int words, NativeTaskDecoder<T> decode)
    {
        ++m_callbackDepth;
        try
        {
            Span<uint> output = words <= 64 ? stackalloc uint[words] : new uint[words];
            nint error = 0;
            fixed (uint* result = output)
            {
                var status = m_api.ReadTask(handle, result, &error);
                if (status == TaskPending)
                {
                    return new(TaskReadState.Pending, default!);
                }
                if (status == TaskCanceled)
                {
                    return new(TaskReadState.Canceled, default!);
                }
                Check(status, error);
            }
            return new(TaskReadState.Succeeded, decode(this, output));
        }
        catch (Exception failure)
        {
            return new(TaskReadState.Faulted, default!, failure);
        }
        finally
        {
            --m_callbackDepth;
        }
    }

    private void CollectTasks()
    {
        if (m_tasks.Count == 0 || m_callbackDepth != 0 || m_api.TakeTaskSignals() == 0)
        {
            return;
        }

        for (var index = m_tasks.Count - 1; index >= 0; --index)
        {
            var task = m_tasks[index];
            if (task.TryComplete(this))
            {
                m_tasks.RemoveAt(index);
                task.Release(this);
            }
        }
    }

    private void CancelPendingTasks()
    {
        foreach (var task in m_tasks)
        {
            task.Cancel();
            task.Release(this);
        }
        m_tasks.Clear();
    }

    private enum TaskReadState
    {
        Pending,
        Succeeded,
        Canceled,
        Faulted,
    }

    private readonly record struct TaskOutcome<T>(TaskReadState State, T Value, Exception? Failure = null)
    {
        public Task<T> AsTask(CancellationToken token)
        {
            if (State == TaskReadState.Succeeded)
            {
                return Task.FromResult(Value);
            }

            // Preserve the default token on cancellation initiated by the native operation.
            var completion = new TaskCompletionSource<T>();
            Complete(completion, token);
            return completion.Task;
        }

        public void Complete(TaskCompletionSource<T> completion, CancellationToken token)
        {
            switch (State)
            {
                case TaskReadState.Succeeded:
                    completion.SetResult(Value);
                    break;
                case TaskReadState.Canceled:
                    completion.SetCanceled(token.IsCancellationRequested ? token : default);
                    break;
                case TaskReadState.Faulted:
                    completion.SetException(Failure!);
                    break;
            }
        }
    }

    private sealed class TaskCancellation(NativeObjectRuntime runtime) : IDisposable
    {
        private CancellationTokenRegistration m_registration;
        public nint Handle { get; private set; }

        public void Register(CancellationToken token)
        {
            nint source = 0;
            nint error = 0;
            runtime.Check(runtime.m_api.CreateCancellation(&source, &error), error);
            Handle = source;
            m_registration = token.UnsafeRegister(static state => ((TaskCancellation)state!).Cancel(), this);
        }

        // The CLR callback touches only the independent native cancellation source.
        public void Cancel()
        {
            runtime.m_api.Cancel(Handle);
        }

        public void Dispose()
        {
            // Dispose waits for any running callback before the source is freed.
            m_registration.Dispose();
            if (Handle != 0)
            {
                runtime.m_api.ReleaseCancellation(Handle);
            }
        }
    }

    private abstract class PendingTask(nint handle, TaskCancellation? cancellation)
    {
        protected nint Handle { get; } = handle;

        public void Cancel()
        {
            cancellation?.Cancel();
            SetCanceled();
        }

        public void Release(NativeObjectRuntime runtime)
        {
            cancellation?.Dispose();
            runtime.m_api.Release(Handle);
        }

        protected abstract void SetCanceled();
        public abstract bool TryComplete(NativeObjectRuntime runtime);
    }

    private sealed class PendingTask<T>(nint handle, TaskCancellation? cancellation, CancellationToken token, int words,
        NativeTaskDecoder<T> decode) : PendingTask(handle, cancellation)
    {
        private readonly TaskCompletionSource<T> m_completion = new(TaskCreationOptions.RunContinuationsAsynchronously);
        public Task<T> Task => m_completion.Task;

        protected override void SetCanceled()
        {
            m_completion.SetCanceled(token.IsCancellationRequested ? token : default);
        }

        public override bool TryComplete(NativeObjectRuntime runtime)
        {
            var outcome = runtime.ReadTask(Handle, words, decode);
            if (outcome.State == TaskReadState.Pending)
            {
                return false;
            }
            outcome.Complete(m_completion, token);
            return true;
        }
    }
}
