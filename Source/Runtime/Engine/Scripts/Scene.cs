namespace libe;

public sealed partial class Scene
{
    /// <summary>Constructs and registers a native Actor in this Scene.</summary>
    public Actor CreateActor()
    {
        return CreateActor(typeof(Actor));
    }

    /// <summary>Constructs and registers a mapped native Actor using its parameterless constructor.</summary>
    public T CreateActor<T>() where T : Actor
    {
        return (T)CreateActor(typeof(T));
    }
}
