using System.ComponentModel;
using System.Runtime.InteropServices;

namespace libe;

/// <summary>Owned data for the scene property transfer callback.</summary>
[EditorBrowsable(EditorBrowsableState.Never)]
public sealed class ScenePropertyPayload
{
    internal ScenePropertyPayload(byte[] bytes)
    {
        Bytes = bytes;
    }

    internal byte[] Bytes { get; }
}

/// <summary>Transfers scene property data through a synchronous generated callback.</summary>
[EditorBrowsable(EditorBrowsableState.Never)]
[StructLayout(LayoutKind.Sequential)]
public readonly struct ScenePropertyBytes
{
    private readonly ulong m_address;
    private readonly ulong m_length;

    private ScenePropertyBytes(nint address, int length)
    {
        m_address = (ulong)address;
        m_length = (ulong)length;
    }

    public static PinnedArgument Pin(ScenePropertyPayload value) => new(value.Bytes);

    public static unsafe ScenePropertyPayload FromBoundary(ScenePropertyBytes value) =>
        new(value.m_length == 0 ? [] : new ReadOnlySpan<byte>((byte*)value.m_address, checked((int)value.m_length)).ToArray());

    public ref struct PinnedArgument
    {
        private GCHandle m_pin;

        public ScenePropertyBytes Value { get; }

        internal PinnedArgument(byte[] bytes)
        {
            m_pin = GCHandle.Alloc(bytes, GCHandleType.Pinned);
            Value = new(m_pin.AddrOfPinnedObject(), bytes.Length);
        }

        public void Dispose()
        {
            if (m_pin.IsAllocated)
            {
                m_pin.Free();
            }
        }
    }
}
