namespace Libe;

/// <summary>The managed inheritance root for engine objects.</summary>
/// <remarks>Native identity, ownership and destruction are connected by the future object-lifetime bridge.</remarks>
public abstract partial class Object
{
    protected Object()
    {
    }
}
