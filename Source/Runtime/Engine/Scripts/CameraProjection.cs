namespace libe;

public enum CameraProjection
{
    Perspective,
    Orthographic,
}

public static class CameraProjectionBinding
{
    public static int ToBoundary(CameraProjection value)
    {
        return (int)value;
    }

    public static CameraProjection FromBoundary(int value)
    {
        return (CameraProjection)value;
    }
}
