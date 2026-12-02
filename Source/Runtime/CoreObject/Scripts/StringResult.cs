using System.ComponentModel;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;

namespace libe;

/// <summary>Return-only owned UTF-16 wire value, consumed once by the receiving converter.</summary>
[EditorBrowsable(EditorBrowsableState.Never)]
[StructLayout(LayoutKind.Sequential)]
public readonly unsafe struct StringResult
{
    private readonly char* m_data;
    private readonly nuint m_length;
    private readonly delegate* unmanaged[Cdecl]<char*, void> m_release;

    private StringResult(char* data, int length, delegate* unmanaged[Cdecl]<char*, void> release)
    {
        m_data = data;
        m_length = (nuint)length;
        m_release = release;
    }

    public static string FromBoundary(StringResult value)
    {
        try
        {
            return value.m_length == 0 ? string.Empty : new string(value.m_data, 0, checked((int)value.m_length));
        }
        finally
        {
            if (value.m_data != null)
            {
                value.m_release(value.m_data);
            }
        }
    }

    public static StringResult ToBoundary(string value)
    {
        if (value.Length == 0)
        {
            return default;
        }

        var data = (char*)NativeMemory.Alloc((nuint)value.Length, (nuint)sizeof(char));
        value.AsSpan().CopyTo(new Span<char>(data, value.Length));
        return new StringResult(data, value.Length, &Release);
    }

    [UnmanagedCallersOnly(CallConvs = new[]
    {
        typeof(CallConvCdecl),
    })]
    private static void Release(char* data)
    {
        NativeMemory.Free(data);
    }
}
