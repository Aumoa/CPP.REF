using System.Text;

namespace libe;

/// <summary>Shared synchronous entry boundary used by generated desktop entrypoints.</summary>
/// <remarks>The hosting ABI supplies valid pointers, an owner-thread callback and a writable error buffer with capacity greater than zero.</remarks>
public static unsafe class ScriptApplication
{
    public static int Run(nint objectApi, delegate* unmanaged[Cdecl]<nint, int> nativeRun,
        nint context, byte* error, int errorCapacity, Action startup)
    {
        try
        {
            using var runtime = NativeObjectRuntime.Initialize(objectApi);
            startup();
            return nativeRun(context);
        }
        catch (Exception exception)
        {
            return ReportFailure(exception, error, errorCapacity);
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
