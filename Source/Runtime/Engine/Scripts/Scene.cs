namespace libe;

public sealed partial class Scene
{
    /// <summary>Constructs a mapped native Actor or a C# subclass, then registers it in this Scene.</summary>
    public Actor CreateActor(global::System.Type type)
    {
        var nativeType = NativeObjectRuntime.GetMappedType(type);
        if (nativeType == type)
        {
            return CreateNativeActor(type);
        }
        if (!typeof(Actor).IsAssignableFrom(type))
        {
            throw new ArgumentException("The requested type must derive from Actor.", nameof(type));
        }

        var actor = (Actor)NativeObjectRuntime.CreateInstance(type);
        try
        {
            AddActor(actor);
            return actor;
        }
        catch
        {
            actor.Dispose();
            throw;
        }
    }

    /// <summary>Constructs and registers a native Actor in this Scene.</summary>
    public Actor CreateActor()
    {
        return CreateActor(typeof(Actor));
    }

    /// <summary>Constructs and registers an Actor using its native or C# parameterless constructor.</summary>
    public T CreateActor<T>() where T : Actor
    {
        return (T)CreateActor(typeof(T));
    }
}
