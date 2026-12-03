using System.Reflection;
using System.Runtime.Loader;

namespace libe;

/// <summary>Constructs the managed Actor types named by authored scenes.</summary>
public sealed class SceneActorFactory : ScriptActorFactory
{
    private readonly Dictionary<global::System.Type, ScenePropertyCodec?> m_properties = new();

    public override void Create(string type)
    {
        var separator = type.LastIndexOf(',');
        var fullName = separator < 0 ? string.Empty : type[..separator].Trim();
        var simpleAssemblyName = separator < 0 ? string.Empty : type[(separator + 1)..].Trim();
        if (fullName.Length == 0 || simpleAssemblyName.Length == 0 ||
            simpleAssemblyName.Any(character => !char.IsAsciiLetterOrDigit(character) && character is not ('.' or '_' or '-')))
        {
            throw new ArgumentException("A Script actor requires 'TypeName, AssemblyName'.", nameof(type));
        }

        var engine = typeof(Actor).Assembly;
        var loadContext = AssemblyLoadContext.GetLoadContext(engine)!;
        var assemblyName = new AssemblyName(simpleAssemblyName);
        Assembly assembly;
        try
        {
            assembly = loadContext.LoadFromAssemblyName(assemblyName);
        }
        catch (FileNotFoundException)
        {
            var path = Path.Combine(Path.GetDirectoryName(engine.Location)!, simpleAssemblyName + ".dll");
            assembly = loadContext.LoadFromAssemblyPath(path);
        }

        var actorType = assembly.GetType(fullName, throwOnError: true)!;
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

    public override void TransferProperties(ScenePropertyOperation operation, ScenePropertyPayload data)
    {
        var actor = GetPropertyActor();
        var type = actor.GetType();
        if (!m_properties.TryGetValue(type, out var codec))
        {
            codec = ScenePropertyCodec.Find(type);
            m_properties.Add(type, codec);
        }

        switch (operation)
        {
        case ScenePropertyOperation.Describe:
            if (codec is not null)
            {
                SubmitPropertyBytes(new(codec.Descriptor));
            }
            break;
        case ScenePropertyOperation.Capture:
            if (codec is not null)
            {
                SubmitPropertyBytes(new(codec.Capture(actor)));
            }
            break;
        case ScenePropertyOperation.RestoreYaml:
        case ScenePropertyOperation.RestoreCooked:
            RequireSchema().Restore(actor, data.Bytes, sparse: operation == ScenePropertyOperation.RestoreYaml);
            break;
        default:
            throw new ArgumentOutOfRangeException(nameof(operation));
        }

        ScenePropertyCodec RequireSchema() => codec ??
            throw new InvalidDataException($"No scene property schema for Script Actor '{type}'.");
    }
}
