using System.Reflection;
using System.Runtime.Loader;

namespace libe;

/// <summary>Constructs the managed Actor types named by authored scenes.</summary>
public sealed class SceneActorFactory : ScriptActorFactory
{
    public override void Create(ScriptText type)
    {
        var identity = type.ToString().Split(',', 2, StringSplitOptions.TrimEntries);
        if (identity.Length != 2 || identity[1].Length == 0 ||
            identity[1].Any(character => !char.IsAsciiLetterOrDigit(character) && character is not ('.' or '_' or '-')))
        {
            throw new ArgumentException("A Script actor requires 'TypeName, AssemblyName'.", nameof(type));
        }

        var engine = typeof(Actor).Assembly;
        var loadContext = AssemblyLoadContext.GetLoadContext(engine)!;
        var assemblyName = new AssemblyName(identity[1]);
        Assembly assembly;
        try
        {
            assembly = loadContext.LoadFromAssemblyName(assemblyName);
        }
        catch (FileNotFoundException)
        {
            var path = Path.Combine(Path.GetDirectoryName(engine.Location)!, identity[1] + ".dll");
            assembly = loadContext.LoadFromAssemblyPath(path);
        }

        var actorType = assembly.GetType(identity[0], throwOnError: true)!;
        if (!actorType.IsSubclassOf(typeof(Actor)) || actorType.IsAbstract || !actorType.IsVisible ||
            NativeObjectRuntime.GetMappedType(actorType) == actorType)
        {
            throw new InvalidOperationException($"{type} must name a public C# Actor subclass.");
        }

        var actor = (Actor)NativeObjectRuntime.CreateInstance(actorType);
        try
        {
            Submit(actor);
        }
        catch
        {
            actor.Dispose();
            throw;
        }
    }
}
