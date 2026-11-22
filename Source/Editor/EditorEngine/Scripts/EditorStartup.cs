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

        actor.SetTransform(new Transformf(new Vector3f(1, 2, 3), Quaternionf.Identity(), new Vector3f(1)));
        actor.TickEnabled = true;
        if (!actor.TickEnabled)
        {
            throw new InvalidOperationException("The native Actor tick setting was not updated.");
        }
        actor.TickEnabled = false;
        actor.ClearComponents();

        Console.WriteLine("Managed startup: created libe.Actor.");
    }
}
