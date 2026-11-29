namespace libe;

/// <summary>A generated function descriptor, resolved once on first use in each runtime session.</summary>
/// <remarks>Only generated bindings should construct descriptors. Access is serialized by the owner session.</remarks>
public sealed class NativeFunction
{
    private readonly string m_name;
    private readonly string m_diagnosticName;
    private NativeObjectRuntime? m_runtime;
    private nint m_handle;
#if DEBUG
    private readonly int m_argumentWords;
    private readonly int m_resultWords;
#endif

    public NativeFunction(string name, string diagnosticName, int argumentWords, int resultWords)
    {
        m_name = name;
        m_diagnosticName = diagnosticName;
#if DEBUG
        m_argumentWords = argumentWords;
        m_resultWords = resultWords;
#endif
    }

#if DEBUG
    internal void ValidateBufferLengths(int argumentWords, int resultWords)
    {
        if (argumentWords != m_argumentWords || resultWords != m_resultWords)
        {
            throw new ArgumentException($"Binding buffers do not match {m_diagnosticName}. " +
                $"Expected {m_argumentWords} argument and {m_resultWords} result words, " +
                $"received {argumentWords} and {resultWords}.");
        }
    }
#endif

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
