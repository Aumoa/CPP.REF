using System.ComponentModel;
using System.Runtime.InteropServices;

namespace libe;

/// <summary>Generated bindings wire value. Use string in authored Script APIs.</summary>
[EditorBrowsable(EditorBrowsableState.Never)]
[StructLayout(LayoutKind.Sequential)]
public readonly struct ScriptText
{
    private readonly ulong m_address;
    private readonly ulong m_length;

    private ScriptText(nint address, int length)
    {
        m_address = (ulong)address;
        m_length = (ulong)length;
    }

    public static PinnedArgument Pin(string value)
    {
        return new PinnedArgument(value);
    }

    public static unsafe string FromBoundary(ScriptText value)
    {
        return value.m_length == 0 ? string.Empty :
            new string((char*)value.m_address, 0, checked((int)value.m_length));
    }

    /// <summary>Owns the string pin until the synchronous native call completes.</summary>
    public ref struct PinnedArgument
    {
        private GCHandle m_pin;

        public ScriptText Value
        {
            get;
        }

        internal PinnedArgument(string value)
        {
            ArgumentNullException.ThrowIfNull(value);
            m_pin = GCHandle.Alloc(value, GCHandleType.Pinned);
            Value = new ScriptText(m_pin.AddrOfPinnedObject(), value.Length);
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
