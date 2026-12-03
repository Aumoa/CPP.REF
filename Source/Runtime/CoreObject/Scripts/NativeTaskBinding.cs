namespace libe;

// Used by generated wrappers to decode a completion on the binding session's owner thread.
public delegate T NativeTaskDecoder<T>(ReadOnlySpan<uint> result);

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
            var operation = new PendingTask<T>(token, resultWords, decode);
            var tracked = false;
            try
            {
                if (cancellationOffset >= 0)
                {
                    BindingValue.Write(arguments[cancellationOffset..], operation.RegisterCancellation(this));
                }

                Span<uint> output = stackalloc uint[2];
                InvokeMethod(receiver, function, arguments, output);
                operation.Handle = BindingValue.Read<nint>(output);
                if (!ReadTask(operation))
                {
                    m_tasks.Add(operation);
                    tracked = true;
                }
                return operation.Task;
            }
            finally
            {
                if (!tracked)
                {
                    operation.Release(this);
                }
            }
        }
    }

    private bool ReadTask(PendingTask operation)
    {
        ++m_callbackDepth;
        try
        {
            return operation.TryRead(this);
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
            if (ReadTask(task))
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
            task.Cancel(this);
            task.Release(this);
        }
        m_tasks.Clear();
    }

    private abstract class PendingTask(CancellationToken token)
    {
        protected CancellationToken Token { get; } = token;
        private nint m_source;
        private CancellationTokenRegistration m_registration;

        public nint Handle { get; set; }

        public nint RegisterCancellation(NativeObjectRuntime runtime)
        {
            if (!Token.CanBeCanceled)
            {
                return 0;
            }

            nint source = 0;
            nint error = 0;
            runtime.Check(runtime.m_api.CreateCancellation(&source, &error), error);
            m_source = source;
            var cancellationHandle = source;
            var cancel = runtime.m_api.Cancel;
            // The callback touches only the independent native cancellation source.
            m_registration = Token.UnsafeRegister(_ => cancel(cancellationHandle), null);
            return source;
        }

        public void Cancel(NativeObjectRuntime runtime)
        {
            if (m_source != 0)
            {
                runtime.m_api.Cancel(m_source);
            }
            SetCanceled(Token.IsCancellationRequested ? Token : default);
        }

        public void Release(NativeObjectRuntime runtime)
        {
            // Dispose waits for any running callback before the source is freed.
            m_registration.Dispose();
            if (m_source != 0)
            {
                runtime.m_api.ReleaseCancellation(m_source);
            }
            if (Handle != 0)
            {
                runtime.m_api.Release(Handle);
            }
        }

        protected abstract void SetCanceled(CancellationToken token);
        public abstract bool TryRead(NativeObjectRuntime runtime);
    }

    private sealed class PendingTask<T>(CancellationToken token, int words, NativeTaskDecoder<T> decode) : PendingTask(token)
    {
        private readonly TaskCompletionSource<T> m_completion = new(TaskCreationOptions.RunContinuationsAsynchronously);
        public Task<T> Task => m_completion.Task;

        protected override void SetCanceled(CancellationToken token)
        {
            m_completion.SetCanceled(token);
        }

        public override bool TryRead(NativeObjectRuntime runtime)
        {
            try
            {
                Span<uint> output = words <= 64 ? stackalloc uint[words] : new uint[words];
                nint error = 0;
                fixed (uint* result = output)
                {
                    var status = runtime.m_api.ReadTask(Handle, result, &error);
                    if (status == TaskPending)
                    {
                        return false;
                    }
                    if (status == TaskCanceled)
                    {
                        SetCanceled(Token.IsCancellationRequested ? Token : default);
                        return true;
                    }
                    runtime.Check(status, error);
                }
                m_completion.SetResult(decode(output));
            }
            catch (Exception failure)
            {
                m_completion.SetException(failure);
            }
            return true;
        }
    }
}
