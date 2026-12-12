using libe;

namespace ServerProcess;

public static class Startup
{
    public static void Start()
    {
#if !LIBE_SERVER
        throw new InvalidOperationException("Expected the managed Server configuration.");
#else
        new SceneActorFactory().RegisterForPlayerStartup();
        Console.WriteLine("startup");
#endif
    }
}
