using System.Runtime.InteropServices;

namespace libe;

/// <summary>UTF-16 text valid for the duration of a synchronous binding call.</summary>
[StructLayout(LayoutKind.Sequential)]
public readonly struct ScriptText
{
    private readonly ulong m_address;
    private readonly ulong m_length;

    private unsafe ScriptText(char* data, int length)
    {
        m_address = (ulong)data;
        m_length = (ulong)length;
    }

    public static unsafe T With<T>(string text, Func<ScriptText, T> call)
    {
        ArgumentNullException.ThrowIfNull(text);
        fixed (char* data = text)
        {
            return call(new ScriptText(data, text.Length));
        }
    }

    public override unsafe string ToString()
    {
        return m_length == 0 ? string.Empty : new string((char*)m_address, 0, checked((int)m_length));
    }

    public static ScriptText ToBoundary(ScriptText value) => value;
    public static ScriptText FromBoundary(ScriptText value) => value;
}
