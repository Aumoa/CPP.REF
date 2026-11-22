namespace libe;

/// <summary>The managed inheritance root for engine objects.</summary>
/// <remarks>Generated constructors create a native object; the parameterless protected constructor is managed-only.</remarks>
public abstract partial class Object : IDisposable
{
    private readonly NativeBindingHandle? m_native;

    protected Object()
    {
    }

    protected Object(string nativeType)
    {
        m_native = NativeObjectRuntime.Create(nativeType);
        m_native.Runtime.RegisterWrapper(this, m_native);
    }

    /// <summary>Adopts an existing lease without constructing another native object.</summary>
    protected Object(NativeObjectReference reference)
    {
        m_native = reference.Take();
        m_native.Runtime.RegisterWrapper(this, m_native);
    }

    internal NativeBindingHandle? NativeHandle => m_native;

    protected NativeObjectArgument RetainNativeObject(Object? value, bool required)
    {
        var receiver = m_native ?? throw new InvalidOperationException("This managed object has no native instance.");
        return receiver.Runtime.RetainArgument(value, required);
    }

    protected T? ReceiveNativeObject<T>(nint lease, bool required) where T : Object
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

    public static bool Destroy(Object? value)
    {
        try
        {
            return value?.m_native is { } handle && handle.Runtime.Query(handle, destroy: true);
        }
        finally
        {
            GC.KeepAlive(value);
        }
    }

    /// <summary>Used by generated public instance method wrappers.</summary>
    protected uint InvokeNativeFunction(NativeFunction function, ReadOnlySpan<uint> arguments = default)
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

    protected void InvokeNativeFunction(NativeFunction function, ReadOnlySpan<uint> arguments, Span<uint> result)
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

    // Releasing a wrapper reference is distinct from forcibly destroying its native object.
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
    /// </remarks>
    protected virtual void Dispose(bool disposing)
    {
        m_native?.Dispose();
    }
}
