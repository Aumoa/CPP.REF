namespace libe;

/// <summary>One owned native lease supplied only to a registered existing-object wrapper factory.</summary>
public sealed class NativeObjectReference
{
    private NativeBindingHandle? m_handle;

    internal NativeObjectReference(NativeBindingHandle handle)
    {
        m_handle = handle;
    }

    internal NativeBindingHandle Take()
    {
        var handle = m_handle ?? throw new InvalidOperationException("The native reference was already consumed.");
        m_handle = null;
        return handle;
    }
}

/// <summary>Generated-call scope. Do not copy; dispose once after the invocation.</summary>
public ref struct NativeObjectArgument
{
    private NativeBindingHandle? m_handle;
    private readonly Object? m_owner;

    internal NativeObjectArgument(Object? owner, NativeBindingHandle? handle)
    {
        m_owner = owner;
        m_handle = handle;
    }

    public nint Handle => m_handle?.DangerousGetHandle() ?? 0;

    public void Dispose()
    {
        var handle = m_handle;
        m_handle = null;
        try
        {
            handle?.DangerousRelease();
        }
        finally
        {
            GC.KeepAlive(m_owner);
        }
    }
}
