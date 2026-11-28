using System.Runtime.InteropServices;
using System.Text;

namespace libe;

/// <summary>Shared synchronous entry boundary used by generated desktop entrypoints.</summary>
/// <remarks>The hosting ABI supplies valid pointers, an owner-thread callback and a writable error buffer with capacity greater than zero.</remarks>
public static unsafe class ScriptApplication
{
    public static IReadOnlyList<string> Arguments
    {
        get;
        private set;
    } = Array.Empty<string>();

    /// <summary>Optional window title consumed when managed startup returns to the native engine.</summary>
    public static string? WindowTitle
    {
        get;
        set;
    }

    public static int Run(nint objectApi, delegate* unmanaged[Cdecl]<nint, nint, int> nativeRun,
        nint context, byte* error, int errorCapacity, nint* arguments, int argumentCount, Action startup)
    {
        var previousArguments = Arguments;
        var previousWindowTitle = WindowTitle;
        nint title = 0;
        try
        {
            using var runtime = NativeObjectRuntime.Initialize(objectApi);
            var values = new string[argumentCount];
            for (var index = 0; index < values.Length; ++index)
            {
                values[index] = Marshal.PtrToStringUTF8(arguments[index])!;
            }
            Arguments = Array.AsReadOnly(values);
            WindowTitle = null;
            startup();
            title = Marshal.StringToCoTaskMemUTF8(WindowTitle);
            return nativeRun(context, title);
        }
        catch (Exception exception)
        {
            return ReportFailure(exception, error, errorCapacity);
        }
        finally
        {
            Marshal.FreeCoTaskMem(title);
            WindowTitle = previousWindowTitle;
            Arguments = previousArguments;
        }
    }

    public static int ReportFailure(Exception exception, byte* error, int errorCapacity)
    {
        // The caller owns this bounded UTF-8 buffer. Never unwind a CLR exception
        // through the unmanaged entrypoint, including while reporting a failure.
        try
        {
            var output = new Span<byte>(error, errorCapacity - 1);
            Encoding.UTF8.GetEncoder().Convert(exception.ToString().AsSpan(), output, flush: true,
                out _, out var written, out _);
            error[written] = 0;
        }
        catch
        {
            error[0] = 0;
        }

        return -1;
    }
}
