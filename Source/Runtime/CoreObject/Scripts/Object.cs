namespace libe;

/// <summary>The managed inheritance root for engine objects.</summary>
/// <remarks>Generated constructors create a native object; the parameterless protected constructor is managed-only.</remarks>
public abstract partial class Object : IDisposable
{
    private readonly NativeBindingHandle? m_native;
    private readonly bool m_isManagedDerived;

    protected Object()
    {
    }

    protected Object(string nativeType)
    {
        m_native = NativeObjectRuntime.Create(nativeType, this);
        m_isManagedDerived = NativeObjectRuntime.IsManagedDerived(GetType());
        try
        {
            m_native.Runtime.RegisterWrapper(this, m_native);
        }
        catch
        {
            try
            {
                m_native.Runtime.Query(m_native, destroy: true);
            }
            finally
            {
                m_native.Dispose();
            }
            throw;
        }
    }

    /// <summary>Adopts an existing lease without constructing another native object.</summary>
    protected Object(NativeObjectReference reference)
    {
        m_native = reference.Take();
        m_native.Runtime.RegisterWrapper(this, m_native);
    }

    internal NativeBindingHandle? NativeHandle => m_native;

    internal bool DispatchNativeVirtual(string method, ReadOnlySpan<uint> arguments, Span<uint> result)
    {
        return TryInvokeNativeVirtual(method, arguments, result);
    }

    protected virtual bool TryInvokeNativeVirtual(string method, ReadOnlySpan<uint> arguments, Span<uint> result)
    {
        return false;
    }

    private NativeObjectArgument RetainNativeObject(Object? value, bool required)
    {
        var receiver = m_native ?? throw new InvalidOperationException("This managed object has no native instance.");
        return receiver.Runtime.RetainArgument(value, required);
    }

    private T? ReceiveNativeObject<T>(nint lease, bool required) where T : Object
    {
        try
        {
            return m_native!.Runtime.ReceiveObject<T>(lease, required);
        }
        finally
        {
            GC.KeepAlive(this);
        }
    }

    ~Object()
    {
        Dispose(false);
    }

    public bool IsAlive
    {
        get
        {
            try
            {
                return m_native is not null && m_native.Runtime.Query(m_native, destroy: false);
            }
            finally
            {
                GC.KeepAlive(this);
            }
        }
    }

    /// <summary>Forces native destruction, then disposes the wrapper if destruction succeeded.</summary>
    /// <returns>Whether this call invalidated a live native object.</returns>
    public static bool Destroy(Object? value)
    {
        try
        {
            if (value is null || !value.DestroyNative())
            {
                return false;
            }

            value.Dispose();
            return true;
        }
        finally
        {
            GC.KeepAlive(value);
        }
    }

    private bool DestroyNative()
    {
        return m_native is { } handle && handle.Runtime.Query(handle, destroy: true);
    }

    /// <summary>Used by generated public instance method wrappers.</summary>
    private uint InvokeNativeFunction(NativeFunction function, ReadOnlySpan<uint> arguments)
    {
        try
        {
            var handle = m_native ?? throw new InvalidOperationException("This managed object has no native instance.");
            return handle.Runtime.InvokeMethod(handle, function, arguments);
        }
        finally
        {
            GC.KeepAlive(this);
        }
    }

    private void InvokeNativeFunction(NativeFunction function, ReadOnlySpan<uint> arguments, Span<uint> result)
    {
        try
        {
            var handle = m_native ?? throw new InvalidOperationException("This managed object has no native instance.");
            handle.Runtime.InvokeMethod(handle, function, arguments, result);
        }
        finally
        {
            GC.KeepAlive(this);
        }
    }

    private Task<T> InvokeNativeTask<T>(NativeFunction function, Span<uint> arguments, int cancellationOffset,
        CancellationToken token, int resultWords, NativeTaskDecoder<T> decode)
    {
        try
        {
            var handle = m_native ?? throw new InvalidOperationException("This managed object has no native instance.");
            return handle.Runtime.InvokeTask(handle, function, arguments, cancellationOffset, token, resultWords, decode);
        }
        finally
        {
            GC.KeepAlive(this);
        }
    }

    // Registered wrappers release a lease; authored C# subclasses also destroy their native peer.
    public void Dispose()
    {
        Dispose(true);
        GC.SuppressFinalize(this);
    }

    /// <summary>Releases this wrapper's native lease and any resources owned by a derived wrapper.</summary>
    /// <remarks>
    /// Overrides must be idempotent and call base.Dispose(disposing). Release managed resources only when
    /// disposing is true. The false path can run on a partially constructed object, must not throw, and
    /// must not call thread-affine native APIs. The SafeHandle release below queues foreign-thread cleanup.
    /// Explicit disposal of an authored C# subclass destroys its native peer on the owner thread.
    /// After Destroy, this hook runs with an already invalidated native peer.
    /// </remarks>
    protected virtual void Dispose(bool disposing)
    {
        if (disposing && m_isManagedDerived)
        {
            DestroyNative();
        }
        m_native?.Dispose();
    }
}
