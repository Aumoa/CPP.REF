using System.Runtime.CompilerServices;
using System.Runtime.ExceptionServices;
using System.Runtime.InteropServices;

namespace libe;

public sealed unsafe partial class NativeObjectRuntime
{
    [StructLayout(LayoutKind.Sequential)]
    private struct ManagedCallbacks
    {
        public nint Context;
        public delegate* unmanaged[Cdecl]<nint, char*, uint, uint*, uint, uint*, uint, nint*, int> Invoke;
        public delegate* unmanaged[Cdecl]<nint, nuint, void> Lifetime;
        public delegate* unmanaged[Cdecl]<nint, void> Release;
        public delegate* unmanaged[Cdecl]<nint, void> ReleaseError;
        public delegate* unmanaged[Cdecl]<nint, nint> NativeError;
    }

    private sealed class ManagedPeer(Object wrapper)
    {
        public readonly WeakReference<Object> Weak = new(wrapper);
        public Object? Strong;

        public ManagedCallbacks CreateCallbacks()
        {
            return new ManagedCallbacks
            {
                Context = GCHandle.ToIntPtr(GCHandle.Alloc(this)),
                Invoke = &InvokeVirtual,
                Lifetime = &UpdateLifetime,
                Release = &ReleasePeer,
                ReleaseError = &ReleaseManagedError,
                NativeError = &GetNativeError,
            };
        }
    }

    // Generated dispatchers know their exact slot counts; the ABI supplies those buffers.
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int InvokeVirtual(nint context, char* method, uint length, uint* arguments, uint argumentCount, uint* result, uint resultCount, nint* error)
    {
        *error = 0;
        try
        {
            var runtime = s_current ?? throw new InvalidOperationException("The native object runtime is not initialized.");
            runtime.RequireOwner();
            var peer = (ManagedPeer)GCHandle.FromIntPtr(context).Target!;
            if (!peer.Weak.TryGetTarget(out var wrapper))
            {
                throw new ObjectDisposedException("The managed virtual receiver has been collected.");
            }
            ++runtime.m_callbackDepth;
            try
            {
                if (!wrapper.DispatchNativeVirtual(new string(method, 0, checked((int)length)),
                    new ReadOnlySpan<uint>(arguments, checked((int)argumentCount)), new Span<uint>(result, checked((int)resultCount))))
                {
                    throw new MissingMethodException("No generated managed virtual dispatcher matched the native call.");
                }
            }
            finally
            {
                --runtime.m_callbackDepth;
                GC.KeepAlive(wrapper);
            }
            return 0;
        }
        catch (Exception exception)
        {
            try
            {
                *error = GCHandle.ToIntPtr(GCHandle.Alloc(ExceptionDispatchInfo.Capture(exception)));
            }
            catch
            {
            }
            return 1;
        }
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static void UpdateLifetime(nint context, nuint count)
    {
        var peer = (ManagedPeer)GCHandle.FromIntPtr(context).Target!;
        // One strong native reference belongs to the wrapper lease itself.
        peer.Strong = count > 1 && peer.Weak.TryGetTarget(out var wrapper) ? wrapper : null;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static void ReleasePeer(nint context)
    {
        var handle = GCHandle.FromIntPtr(context);
        ((ManagedPeer)handle.Target!).Strong = null;
        handle.Free();
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static void ReleaseManagedError(nint token)
    {
        GCHandle.FromIntPtr(token).Free();
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static nint GetNativeError(nint token)
    {
        var failure = (ExceptionDispatchInfo)GCHandle.FromIntPtr(token).Target!;
        return failure.SourceException is NativeException native ? native.NativeError : 0;
    }
}
