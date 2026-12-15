using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.Loader;

namespace libe;

/// <summary>Constructs the managed Actor types named by authored scenes.</summary>
public class SceneActorFactory : ScriptActorFactory
{
    private readonly ConditionalWeakTable<global::System.Type, ScenePropertyCodec?> m_properties = new();

    public override void Create(string type) => CreateObject(type, typeof(Actor));

    public override void CreateComponent(string type) => CreateObject(type, typeof(Component));

    private void CreateObject(string type, global::System.Type expectedBase)
    {
        var separator = type.LastIndexOf(',');
        var fullName = separator < 0 ? string.Empty : type[..separator].Trim();
        var simpleAssemblyName = separator < 0 ? string.Empty : type[(separator + 1)..].Trim();
        if (fullName.Length == 0 || simpleAssemblyName.Length == 0 ||
            simpleAssemblyName.Any(character => !char.IsAsciiLetterOrDigit(character) && character is not ('.' or '_' or '-')))
        {
            throw new ArgumentException("A script object requires 'TypeName, AssemblyName'.", nameof(type));
        }

        var assembly = ResolveScriptAssembly(simpleAssemblyName);
        var objectType = assembly.GetType(fullName, throwOnError: true)!;
        if (!objectType.IsSubclassOf(expectedBase) || objectType.IsAbstract ||
            (expectedBase == typeof(Actor) && !objectType.IsVisible) || NativeObjectRuntime.GetMappedType(objectType) == objectType)
        {
            throw new InvalidOperationException($"{type} must name a constructible C# {expectedBase.Name} subclass.");
        }

        var value = NativeObjectRuntime.CreateInstance(objectType);
        try
        {
            if (value is Actor actor)
            {
                Submit(actor);
            }
            else
            {
                SubmitComponent((Component)value);
            }
        }
        catch
        {
            value.Dispose();
            throw;
        }
    }

    protected virtual Assembly ResolveScriptAssembly(string simpleName)
    {
        var engine = typeof(Actor).Assembly;
        var context = AssemblyLoadContext.GetLoadContext(engine)!;
        var assembly = context.Assemblies.FirstOrDefault(candidate =>
            string.Equals(candidate.GetName().Name, simpleName, StringComparison.OrdinalIgnoreCase));
        if (assembly is not null)
        {
            return assembly;
        }

        // A game's Script assembly can sit beside libe.Engine without a CLR reference from the editor.
        var path = Path.Combine(Path.GetDirectoryName(engine.Location)!, simpleName + ".dll");
        return File.Exists(path) ? context.LoadFromAssemblyPath(path) : context.LoadFromAssemblyName(new AssemblyName(simpleName));
    }

    public override void TransferProperties(ScenePropertyOperation operation, ScenePropertyPayload data)
    {
        var actor = GetPropertyActor();
        var type = actor.GetType();
        var codec = m_properties.GetValue(type, ScenePropertyCodec.Find);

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
