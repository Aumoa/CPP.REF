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

    // Releasing a wrapper reference is distinct from forcibly destroying its native object.
    public void Dispose()
    {
        m_native?.Dispose();
    }
}
