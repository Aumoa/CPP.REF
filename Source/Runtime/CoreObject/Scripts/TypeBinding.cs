namespace libe;

/// <summary>Public mapping converters for native type arguments represented by System.Type.</summary>
public static class TypeBinding
{
    public static nint ToBoundary(global::System.Type value)
    {
        return NativeObjectRuntime.TypeAddress(value);
    }

    // The mapping declares only read-only inputs; native-to-managed results are not supported.
    public static global::System.Type FromBoundary(nint value)
    {
        throw new NotSupportedException("Native type results are not supported by this input-only mapping.");
    }
}
