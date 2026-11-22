namespace libe;

/// <summary>A generated function descriptor, resolved once on first use in each runtime session.</summary>
/// <remarks>Only generated bindings should construct descriptors. Access is serialized by the owner session.</remarks>
public sealed class NativeFunction
{
    private readonly string m_name;
    private readonly string m_diagnosticName;
    private NativeObjectRuntime? m_runtime;
    private nint m_handle;

    public NativeFunction(string name, string diagnosticName)
    {
        m_name = name;
        m_diagnosticName = diagnosticName;
    }

    internal nint Resolve(NativeObjectRuntime runtime)
    {
        if (!ReferenceEquals(m_runtime, runtime))
        {
            var handle = runtime.ResolveMethod(m_name, m_diagnosticName);
            m_handle = handle;
            m_runtime = runtime;
        }
        return m_handle;
    }
}
