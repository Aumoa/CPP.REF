using System.Runtime.InteropServices;
using System.Runtime.CompilerServices;
using System.Runtime.Loader;
using System.Reflection;

namespace libe;

/// <summary>An explicitly initialized, owner-thread session for generated object constructors and instance calls.</summary>
/// <remarks>The host keeps the native API code loaded until this session is disposed.</remarks>
public sealed unsafe partial class NativeObjectRuntime : IDisposable
{
    [StructLayout(LayoutKind.Sequential)]
    private struct ObjectInfo
    {
        public nint Identity;
        public char* NativeName;
        public char* ManagedName;
        public uint NativeLength;
        public uint ManagedLength;
    }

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
        public delegate* unmanaged[Cdecl]<nint, char*, uint, ObjectInfo*, nint*, int> GetInfo;
        public delegate* unmanaged[Cdecl]<char*, uint, nint*, nint*, int> ResolveType;
        public delegate* unmanaged[Cdecl]<char*, uint, char*, uint, char*, uint, ManagedCallbacks*, nint*, nint*, int> CreateManaged;
        public delegate* unmanaged[Cdecl]<nint, nint> ManagedError;
        public delegate* unmanaged[Cdecl]<nint, uint*, nint*, int> ReadTask;
        public delegate* unmanaged[Cdecl]<int> TakeTaskSignals;
        public delegate* unmanaged[Cdecl]<nint*, nint*, int> CreateCancellation;
        public delegate* unmanaged[Cdecl]<nint, void> Cancel;
        public delegate* unmanaged[Cdecl]<nint, void> ReleaseCancellation;
        public delegate* unmanaged[Cdecl]<uint, char*, uint, char*, uint, void> WriteLog;
    }

    private static readonly object s_gate = new();

    internal static bool IsManagedDerived(global::System.Type type)
    {
        lock (s_gate)
        {
            return !s_typeNames.ContainsKey(type);
        }
    }
    private static NativeObjectRuntime? s_current;
    private static readonly Dictionary<string, Func<NativeObjectReference, Object>> s_factories = new()
    {
        ["libe::Object"] = static reference => new RootWrapper(reference),
    };
    private static readonly Dictionary<global::System.Type, string> s_typeNames = new()
    {
        [typeof(Object)] = "libe::Object",
    };
    private static readonly Dictionary<global::System.Type, string> s_generatedTypes = new();
    private readonly Dictionary<nint, WeakReference<Object>> m_wrappers = new();
    private readonly Dictionary<global::System.Type, nint> m_types = new();

    private sealed class RootWrapper(NativeObjectReference reference) : Object(reference)
    {
    }
    private readonly Api m_api;
    private readonly int m_ownerThread = Environment.CurrentManagedThreadId;
    private bool m_isActive = true;
    private int m_callbackDepth;

    internal bool IsCurrent => m_isActive && ReferenceEquals(s_current, this);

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
            if (header[0] != sizeof(Api) || header[1] != 12)
            {
                throw new NotSupportedException("Unsupported native object binding API layout or version.");
            }
            var api = *(Api*)apiAddress;
            if (api.Start == null || api.Create == null || api.IsAlive == null || api.Destroy == null ||
                api.Release == null || api.Collect == null || api.Stop == null || api.ErrorMessage == null || api.ResolveMethod == null || api.InvokeMethod == null || api.GetInfo == null || api.ResolveType == null || api.CreateManaged == null || api.ManagedError == null ||
                api.ReadTask == null || api.TakeTaskSignals == null || api.CreateCancellation == null || api.Cancel == null ||
                api.ReleaseCancellation == null || api.WriteLog == null)
            {
                throw new ArgumentException("Incomplete native object binding API.", nameof(apiAddress));
            }
            var runtime = new NativeObjectRuntime(api);
            if (api.Start() != 0)
            {
                throw new InvalidOperationException("The native object binding session could not start.");
            }
            Log.SetWriter(api.WriteLog);
            s_current = runtime;
            return runtime;
        }
    }

    public void Collect()
    {
        lock (s_gate)
        {
            RequireOwner();
            CollectTasks();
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
            if (m_callbackDepth != 0)
            {
                throw new InvalidOperationException("The binding session cannot close inside a binding callback.");
            }
            CancelPendingTasks();
            if (m_api.Stop() != 0)
            {
                throw new InvalidOperationException("The native object binding session could not stop.");
            }
            Log.SetWriter(null);
            m_wrappers.Clear();
            m_types.Clear();
            m_isActive = false;
            s_current = null;
        }
    }

    internal static nint TypeAddress(global::System.Type managedType)
    {
        ArgumentNullException.ThrowIfNull(managedType);
        lock (s_gate)
        {
            var runtime = s_current ?? throw new InvalidOperationException("The native object runtime is not initialized.");
            runtime.RequireOwner();
            if (runtime.m_types.TryGetValue(managedType, out var existing))
            {
                return existing;
            }
            if (!s_typeNames.TryGetValue(managedType, out var nativeName))
            {
                RuntimeHelpers.RunModuleConstructor(managedType.Module.ModuleHandle);
                if (!s_typeNames.TryGetValue(managedType, out nativeName))
                {
                    throw new ArgumentException("The CLR type must have a declared native Object mapping.", nameof(managedType));
                }
            }
            nint address = 0;
            nint error = 0;
            fixed (char* name = nativeName)
            {
                runtime.Check(runtime.m_api.ResolveType(name, (uint)nativeName.Length, &address, &error), error);
            }
            runtime.m_types.Add(managedType, address);
            return address;
        }
    }

    /// <summary>Returns the closest explicitly mapped native base, without inventing native metadata for a script type.</summary>
    public static global::System.Type GetMappedType(global::System.Type managedType)
    {
        ArgumentNullException.ThrowIfNull(managedType);
        lock (s_gate)
        {
            var runtime = s_current ?? throw new InvalidOperationException("The native object runtime is not initialized.");
            runtime.RequireOwner();
            for (var candidate = managedType; candidate is not null; candidate = candidate.BaseType)
            {
                RuntimeHelpers.RunModuleConstructor(candidate.Module.ModuleHandle);
                if (s_typeNames.ContainsKey(candidate))
                {
                    return candidate;
                }
            }

            throw new ArgumentException("The CLR type must derive from a mapped Object type.", nameof(managedType));
        }
    }

    /// <summary>Runs a public parameterless CLR constructor and preserves its original exception.</summary>
    public static Object CreateInstance(global::System.Type managedType)
    {
        _ = GetMappedType(managedType);
        if (managedType.IsAbstract || managedType.ContainsGenericParameters || managedType.GetConstructor(global::System.Type.EmptyTypes) is null)
        {
            throw new ArgumentException("Script creation requires a concrete Object type with a public parameterless constructor.", nameof(managedType));
        }

        try
        {
            return (Object)Activator.CreateInstance(managedType)!;
        }
        catch (TargetInvocationException error) when (error.InnerException is not null)
        {
            global::System.Runtime.ExceptionServices.ExceptionDispatchInfo.Capture(error.InnerException).Throw();
            throw;
        }
    }

    /// <summary>Registers an exact CLR/native type identity from a public Object mapping.</summary>
    public static void RegisterType(global::System.Type managedType, string nativeType)
    {
        lock (s_gate)
        {
            if (s_typeNames.TryGetValue(managedType, out var existing) && existing != nativeType)
            {
                throw new TypeLoadException($"A different native type is already registered for {managedType}.");
            }
            s_typeNames[managedType] = nativeType;
        }
    }

    /// <summary>Registers a wrapper factory, including for publicly declared manual Object mappings.</summary>
    /// <remarks>The factory must consume the supplied reference in its base constructor exactly once.</remarks>
    public static void RegisterType(global::System.Type managedType, string nativeType, Func<NativeObjectReference, Object> factory)
    {
        ArgumentNullException.ThrowIfNull(factory);
        lock (s_gate)
        {
            if (s_factories.ContainsKey(nativeType))
            {
                throw new TypeLoadException($"A wrapper factory is already registered for {nativeType}.");
            }
            RegisterType(managedType, nativeType);
            s_factories.Add(nativeType, factory);
        }
    }

    private static void RegisterGeneratedType(global::System.Type managedType, string nativeType,
        Func<NativeObjectReference, Object> factory)
    {
        lock (s_gate)
        {
            RegisterType(managedType, nativeType, factory);
            s_generatedTypes.Add(managedType, nativeType);
        }
    }

    private ObjectInfo ReadInfo(NativeBindingHandle handle, string? expectedType = null)
    {
        ObjectInfo info = default;
        nint error = 0;
        fixed (char* expectedName = expectedType)
        {
            Check(m_api.GetInfo(handle.DangerousGetHandle(), expectedName, (uint)(expectedType?.Length ?? 0), &info, &error), error);
        }
        return info;
    }

    internal void RegisterWrapper(Object wrapper, NativeBindingHandle handle)
    {
        lock (s_gate)
        {
            RequireOwner();
            string? expectedType = null;
            for (var type = wrapper.GetType(); type is not null; type = type.BaseType)
            {
                if (s_generatedTypes.TryGetValue(type, out expectedType))
                {
                    break;
                }
            }
            var info = ReadInfo(handle, expectedType);
            handle.Identity = info.Identity;
            m_wrappers[info.Identity] = new WeakReference<Object>(wrapper);
        }
    }

    internal NativeObjectArgument RetainArgument(Object? value, bool required)
    {
        lock (s_gate)
        {
            RequireOwner();
            if (value is null)
            {
                if (required)
                {
                    throw new ArgumentNullException(nameof(value), "SharedRef arguments cannot be null.");
                }
                return new NativeObjectArgument(null, null);
            }
            var handle = value.NativeHandle ?? throw new InvalidOperationException("The object has no native instance.");
            if (handle.Runtime != this)
            {
                throw new InvalidOperationException("The object belongs to a different native session.");
            }
            var retained = false;
            handle.DangerousAddRef(ref retained);
            return new NativeObjectArgument(value, handle);
        }
    }

    internal T? ReceiveObject<T>(nint lease, bool required) where T : Object
    {
        lock (s_gate)
        {
            RequireOwner();
            if (lease == 0)
            {
                if (required)
                {
                    throw new InvalidOperationException("A SharedRef result cannot be null.");
                }
                return null;
            }
            NativeBindingHandle? handle = null;
            var transferred = false;
            try
            {
                handle = new NativeBindingHandle(lease, this);
                var info = ReadInfo(handle);
                if (m_wrappers.TryGetValue(info.Identity, out var weak) && weak.TryGetTarget(out var existing)
                    && existing.NativeHandle is { IsClosed: false })
                {
                    return (T)existing;
                }
                var nativeName = new string(info.NativeName, 0, checked((int)info.NativeLength));
                if (!s_factories.TryGetValue(nativeName, out var factory))
                {
                    var managedName = new string(info.ManagedName, 0, checked((int)info.ManagedLength));
                    var type = Type.GetType(managedName, ResolveWrapperAssembly, null, throwOnError: true)!;
                    RuntimeHelpers.RunModuleConstructor(type.Module.ModuleHandle);
                    if (!s_factories.TryGetValue(nativeName, out factory))
                    {
                        throw new TypeLoadException($"No wrapper factory registered for {nativeName}. Manual mappings must call RegisterType.");
                    }
                }
                var wrapper = factory(new NativeObjectReference(handle));
                if (!ReferenceEquals(wrapper.NativeHandle, handle))
                {
                    throw new InvalidOperationException("A wrapper factory must adopt the supplied native reference.");
                }
                var result = (T)wrapper;
                transferred = true;
                return result;
            }
            finally
            {
                if (!transferred)
                {
                    if (handle is not null)
                    {
                        handle.Dispose();
                    }
                    else
                    {
                        Release(lease);
                    }
                }
            }
        }
    }

    private static Assembly ResolveWrapperAssembly(AssemblyName name)
    {
        var core = typeof(Object).Assembly;
        var context = AssemblyLoadContext.GetLoadContext(core)!;
        try
        {
            return context.LoadFromAssemblyName(name);
        }
        catch (FileNotFoundException) when (core.Location.Length != 0)
        {
            // Target assemblies share the Core output directory, even without a CLR reference edge.
            var path = Path.Combine(Path.GetDirectoryName(core.Location)!, name.Name + ".dll");
            return context.LoadFromAssemblyPath(path);
        }
    }

    internal static NativeBindingHandle Create(string nativeType, Object wrapper)
    {
        lock (s_gate)
        {
            var runtime = s_current ?? throw new InvalidOperationException("The native object binding runtime has not been initialized.");
            runtime.RequireOwner();
            nint handle = 0;
            nint error = 0;
            var managedType = wrapper.GetType();
            var peer = !s_typeNames.ContainsKey(managedType) ? new ManagedPeer(wrapper) : null;
            var fullName = peer is null ? string.Empty : managedType.FullName!;
            var assemblyName = peer is null ? string.Empty : managedType.Assembly.GetName().Name!;
            var callbacks = peer is null ? default : peer.CreateCallbacks();
            fixed (char* name = nativeType)
            fixed (char* managedName = fullName)
            fixed (char* assembly = assemblyName)
            {
                var status = peer is null
                    ? runtime.m_api.Create(name, (uint)nativeType.Length, &handle, &error)
                    : runtime.m_api.CreateManaged(name, (uint)nativeType.Length, managedName, (uint)fullName.Length,
                        assembly, (uint)assemblyName.Length, &callbacks, &handle, &error);
                if (status != 0 && peer is not null)
                {
                    GCHandle.FromIntPtr(callbacks.Context).Free();
                }
                runtime.Check(status, error);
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
            InvokeMethodLocked(handle, function, arguments, result);
        }
    }

    private void InvokeMethodLocked(NativeBindingHandle handle, NativeFunction function,
        ReadOnlySpan<uint> arguments, Span<uint> result)
    {
        var retained = false;
        try
        {
            handle.DangerousAddRef(ref retained);
            nint error = 0;
            var method = function.Resolve(this);
#if DEBUG
            function.ValidateBufferLengths(arguments.Length, result.Length);
#endif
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

    internal void Release(nint handle, nint identity = 0)
    {
        lock (s_gate)
        {
            if (m_isActive)
            {
                if (identity != 0 && m_wrappers.TryGetValue(identity, out var weak) &&
                    (!weak.TryGetTarget(out var wrapper) || wrapper.NativeHandle?.DangerousGetHandle() == handle))
                {
                    m_wrappers.Remove(identity);
                }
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
        var managedError = m_api.ManagedError(error);
        if (managedError != 0)
        {
            var failure = (global::System.Runtime.ExceptionServices.ExceptionDispatchInfo)GCHandle.FromIntPtr(managedError).Target!;
            Release(error);
            failure.Throw();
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

    internal nint Identity
    {
        get;
        set;
    }

    public override bool IsInvalid => handle == 0;

    protected override bool ReleaseHandle()
    {
        Runtime.Release(handle, Identity);
        return true;
    }
}
