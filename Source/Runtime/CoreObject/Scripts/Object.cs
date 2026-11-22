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
    }

    public bool IsAlive => m_native is not null && m_native.Runtime.Query(m_native, destroy: false);

    public static bool Destroy(Object? value) => value?.m_native is { } handle &&
        handle.Runtime.Query(handle, destroy: true);

    /// <summary>Used by generated public instance method wrappers.</summary>
    protected uint InvokeNativeFunction(NativeFunction function, ReadOnlySpan<uint> arguments = default)
    {
        var handle = m_native ?? throw new InvalidOperationException("This managed object has no native instance.");
        return handle.Runtime.InvokeMethod(handle, function, arguments);
    }

    protected void InvokeNativeFunction(NativeFunction function, ReadOnlySpan<uint> arguments, Span<uint> result)
    {
        var handle = m_native ?? throw new InvalidOperationException("This managed object has no native instance.");
        handle.Runtime.InvokeMethod(handle, function, arguments, result);
    }

    // Releasing a wrapper reference is distinct from forcibly destroying its native object.
    public void Dispose()
    {
        m_native?.Dispose();
    }
}
