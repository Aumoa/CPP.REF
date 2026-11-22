namespace libe;

public static class EditorStartup
{
    public static void Start()
    {
        using var actor = new Actor();
        if (!actor.IsAlive)
        {
            throw new InvalidOperationException("The managed startup Actor has no live native instance.");
        }

        Console.WriteLine("Managed startup: created libe.Actor.");
    }
}
