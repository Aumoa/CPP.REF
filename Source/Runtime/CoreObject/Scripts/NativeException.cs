namespace libe;

/// <summary>A native failure whose original exception is retained by an owned native error token.</summary>
public sealed class NativeException : Exception
{
    // SafeHandle queues owner-thread cleanup if this exception is collected on the finalizer thread.
    private readonly NativeBindingHandle? m_error;

    internal NativeException(string message, NativeBindingHandle? error) : base(message)
    {
        m_error = error;
    }
}
