using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;

namespace libe;

/// <summary>Wire copies for generated value bindings, never native object reinterpretation.</summary>
public static class BindingValue
{
    public static void ValidateLayout<T>(int expectedSize) where T : unmanaged
    {
        if (Unsafe.SizeOf<T>() != expectedSize)
        {
            throw new TypeLoadException($"Binding boundary {typeof(T)} must occupy {expectedSize} bytes.");
        }
    }

    public static void Write<T>(Span<uint> destination, T value) where T : unmanaged
    {
        MemoryMarshal.Write(MemoryMarshal.AsBytes(destination), in value);
    }

    public static T Read<T>(ReadOnlySpan<uint> source) where T : unmanaged
    {
        return MemoryMarshal.Read<T>(MemoryMarshal.AsBytes(source));
    }
}
