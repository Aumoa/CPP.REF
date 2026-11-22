namespace libe;

/// <summary>The authored numerical values already use the explicitly tested sequential wire layout.</summary>
public static class NumericsBinding
{
    public static T ToBoundary<T>(T value) where T : unmanaged
    {
        return value;
    }

    public static T FromBoundary<T>(T value) where T : unmanaged
    {
        return value;
    }
}
