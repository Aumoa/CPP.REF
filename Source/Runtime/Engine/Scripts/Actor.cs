namespace libe;

public partial class Actor
{
    /// <summary>Constructs and attaches a registered native component using its parameterless constructor.</summary>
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
