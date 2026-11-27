namespace libe;

public partial class Actor
{
    /// <summary>Constructs a mapped native Component or a C# subclass, then attaches it.</summary>
    public Component AddComponent(global::System.Type type)
    {
        var nativeType = NativeObjectRuntime.GetMappedType(type);
        if (nativeType == type)
        {
            return AddNativeComponent(type);
        }
        if (!typeof(Component).IsAssignableFrom(type))
        {
            throw new ArgumentException("The requested type must derive from Component.", nameof(type));
        }

        var component = (Component)NativeObjectRuntime.CreateInstance(type);
        try
        {
            AttachComponent(component);
            return component;
        }
        catch
        {
            component.Dispose();
            throw;
        }
    }

    /// <summary>Returns the first native or C# Component assignable to the requested CLR type.</summary>
    public Component? GetComponent(global::System.Type type)
    {
        var nativeType = NativeObjectRuntime.GetMappedType(type);
        if (nativeType == type)
        {
            return GetNativeComponent(type);
        }
        if (!typeof(Component).IsAssignableFrom(type))
        {
            throw new ArgumentException("The requested type must derive from Component.", nameof(type));
        }

        Component? candidate = null;
        while ((candidate = FindNextComponent(nativeType, candidate)) is not null)
        {
            if (type.IsInstanceOfType(candidate))
            {
                return candidate;
            }
        }

        return null;
    }

    /// <summary>Constructs and attaches a Component using its native or C# parameterless constructor.</summary>
    public T AddComponent<T>() where T : Component
    {
        return (T)AddComponent(typeof(T));
    }

    /// <summary>Returns the first component assignable to T, or null.</summary>
    public T? GetComponent<T>() where T : Component
    {
        return (T?)GetComponent(typeof(T));
    }
}
