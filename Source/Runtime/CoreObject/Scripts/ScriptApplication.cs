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

    public static int Run(nint objectApi, delegate* unmanaged[Cdecl]<nint, int> nativeRun,
        nint context, byte* error, int errorCapacity, nint* arguments, int argumentCount, Action startup)
    {
        var previousArguments = Arguments;
        try
        {
            using var runtime = NativeObjectRuntime.Initialize(objectApi);
            var values = new string[argumentCount];
            for (var index = 0; index < values.Length; ++index)
            {
                values[index] = Marshal.PtrToStringUTF8(arguments[index])!;
            }
            Arguments = Array.AsReadOnly(values);
            startup();
            return nativeRun(context);
        }
        catch (Exception exception)
        {
            return ReportFailure(exception, error, errorCapacity);
        }
        finally
        {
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
