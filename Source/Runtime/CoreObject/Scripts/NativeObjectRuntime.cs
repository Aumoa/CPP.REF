using System.Runtime.InteropServices;

namespace libe;

/// <summary>An explicitly initialized, owner-thread session for generated object constructors and instance calls.</summary>
/// <remarks>The host keeps the native API code loaded until this session is disposed.</remarks>
public sealed unsafe class NativeObjectRuntime : IDisposable
{
    [StructLayout(LayoutKind.Sequential)]
    private struct Api
    {
        public uint Size;
        public uint Version;
        public delegate* unmanaged[Cdecl]<int> Start;
        public delegate* unmanaged[Cdecl]<char*, uint, nint*, nint*, int> Create;
        public delegate* unmanaged[Cdecl]<nint, int*, nint*, int> IsAlive;
        public delegate* unmanaged[Cdecl]<nint, int*, nint*, int> Destroy;
        public delegate* unmanaged[Cdecl]<nint, void> Release;
        public delegate* unmanaged[Cdecl]<int> Collect;
        public delegate* unmanaged[Cdecl]<int> Stop;
        public delegate* unmanaged[Cdecl]<nint, uint*, byte*> ErrorMessage;
        public delegate* unmanaged[Cdecl]<char*, uint, nint*, nint*, int> ResolveMethod;
        public delegate* unmanaged[Cdecl]<nint, nint, uint*, uint*, nint*, int> InvokeMethod;
    }

    private static readonly object s_gate = new();
    private static NativeObjectRuntime? s_current;
    private readonly Api m_api;
    private readonly int m_ownerThread = Environment.CurrentManagedThreadId;
    private bool m_isActive = true;

    private NativeObjectRuntime(Api api)
    {
        m_api = api;
    }

    public static NativeObjectRuntime Initialize(nint apiAddress)
    {
        lock (s_gate)
        {
            if (s_current is not null)
            {
                throw new InvalidOperationException("An object binding session is already active.");
            }
            if (apiAddress == 0)
            {
                throw new ArgumentNullException(nameof(apiAddress));
            }
            // Read the fixed header before dereferencing the version-dependent remainder.
            var header = (uint*)apiAddress;
            if (header[0] != sizeof(Api) || header[1] != 5)
            {
                throw new NotSupportedException("Unsupported native object binding API layout or version.");
            }
            var api = *(Api*)apiAddress;
            if (api.Start == null || api.Create == null || api.IsAlive == null || api.Destroy == null ||
                api.Release == null || api.Collect == null || api.Stop == null || api.ErrorMessage == null || api.ResolveMethod == null || api.InvokeMethod == null)
            {
                throw new ArgumentException("Incomplete native object binding API.", nameof(apiAddress));
            }
            var runtime = new NativeObjectRuntime(api);
            if (api.Start() != 0)
            {
                throw new InvalidOperationException("The native object binding session could not start.");
            }
            s_current = runtime;
            return runtime;
        }
    }

    public void Collect()
    {
        lock (s_gate)
        {
            RequireOwner();
            if (m_api.Collect() != 0)
            {
                throw new InvalidOperationException("Native object release collection failed.");
            }
        }
    }

    public void Dispose()
    {
        lock (s_gate)
        {
            if (!m_isActive)
            {
                return;
            }
            RequireOwner();
            if (m_api.Stop() != 0)
            {
                throw new InvalidOperationException("The native object binding session could not stop.");
            }
            m_isActive = false;
            s_current = null;
        }
    }

    internal static NativeBindingHandle Create(string nativeType)
    {
        lock (s_gate)
        {
            var runtime = s_current ?? throw new InvalidOperationException("The native object binding runtime has not been initialized.");
            runtime.RequireOwner();
            nint handle = 0;
            nint error = 0;
            fixed (char* name = nativeType)
            {
                runtime.Check(runtime.m_api.Create(name, (uint)nativeType.Length, &handle, &error), error);
            }
            try
            {
                return new NativeBindingHandle(handle, runtime);
            }
            catch
            {
                runtime.Release(handle);
                throw;
            }
        }
    }

    internal bool Query(NativeBindingHandle handle, bool destroy)
    {
        lock (s_gate)
        {
            if (!m_isActive || handle.IsClosed)
            {
                return false;
            }
            RequireOwner();
            var retained = false;
            try
            {
                handle.DangerousAddRef(ref retained);
                var result = 0;
                nint error = 0;
                var status = destroy
                    ? m_api.Destroy(handle.DangerousGetHandle(), &result, &error)
                    : m_api.IsAlive(handle.DangerousGetHandle(), &result, &error);
                Check(status, error);
                return result != 0;
            }
            catch (ObjectDisposedException) when (!retained)
            {
                return false;
            }
            finally
            {
                if (retained)
                {
                    handle.DangerousRelease();
                }
            }
        }
    }

    internal uint InvokeMethod(NativeBindingHandle handle, NativeFunction function, ReadOnlySpan<uint> arguments)
    {
        Span<uint> result = stackalloc uint[]
        {
            0u,
        };
        InvokeMethod(handle, function, arguments, result);
        return result[0];
    }

    internal void InvokeMethod(NativeBindingHandle handle, NativeFunction function, ReadOnlySpan<uint> arguments, Span<uint> result)
    {
        lock (s_gate)
        {
            RequireOwner();
            var retained = false;
            try
            {
                handle.DangerousAddRef(ref retained);
                nint error = 0;
                var method = function.Resolve(this);
                fixed (uint* values = arguments)
                {
                    fixed (uint* output = result)
                    {
                        Check(m_api.InvokeMethod(handle.DangerousGetHandle(), method, values, output, &error), error);
                    }
                }
            }
            finally
            {
                if (retained)
                {
                    handle.DangerousRelease();
                }
            }
        }
    }

    // Called only under the active owner session gate, before the first invocation in this session.
    internal nint ResolveMethod(string name, string diagnosticName)
    {
        nint method = 0;
        nint error = 0;
        fixed (char* text = name)
        {
            try
            {
                Check(m_api.ResolveMethod(text, (uint)name.Length, &method, &error), error);
            }
            catch (NativeException exception)
            {
                exception.Data["NativeFunction"] = diagnosticName;
                throw;
            }
        }
        return method;
    }

    internal void Release(nint handle)
    {
        lock (s_gate)
        {
            if (m_isActive)
            {
                m_api.Release(handle);
                if (m_ownerThread == Environment.CurrentManagedThreadId)
                {
                    m_api.Collect();
                }
            }
        }
    }

    private void RequireOwner()
    {
        ObjectDisposedException.ThrowIf(!m_isActive, this);
        if (m_ownerThread != Environment.CurrentManagedThreadId)
        {
            throw new InvalidOperationException("Native object bindings must be used on their owning thread.");
        }
    }

    private void Check(int status, nint error)
    {
        if (status == 0)
        {
            return;
        }
        if (error == 0)
        {
            throw new NativeException("The native binding call failed without an allocated error token.", null);
        }
        NativeBindingHandle? lease = null;
        var transferred = false;
        try
        {
            lease = new NativeBindingHandle(error, this);
            uint length = 0;
            var text = m_api.ErrorMessage(error, &length);
            var message = text == null ? "Native binding call failed." : Marshal.PtrToStringUTF8((nint)text, checked((int)length))!;
            var exception = new NativeException(message, lease);
            transferred = true;
            throw exception;
        }
        finally
        {
            if (!transferred)
            {
                if (lease is not null)
                {
                    lease.Dispose();
                }
                else
                {
                    Release(error);
                }
            }
        }
    }
}

internal sealed class NativeBindingHandle : SafeHandle
{
    internal NativeObjectRuntime Runtime
    {
        get;
    }

    internal NativeBindingHandle(nint value, NativeObjectRuntime runtime) : base(0, ownsHandle: true)
    {
        Runtime = runtime;
        SetHandle(value);
    }

    public override bool IsInvalid => handle == 0;

    protected override bool ReleaseHandle()
    {
        Runtime.Release(handle);
        return true;
    }
}
