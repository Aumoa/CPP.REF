using System.Reflection;
using System.Runtime.Loader;
using System.Security.Cryptography;

namespace libe;

internal sealed class ReloadableSceneActorFactory : SceneActorFactory
{
    private readonly string m_assemblyName;
    private readonly string m_path;
    private ScriptVersion? m_edit;
    private ScriptVersion? m_candidate;
    private ScriptVersion? m_play;
    private bool m_isCloningPlay;

    internal ReloadableSceneActorFactory(string assemblyName)
    {
        m_assemblyName = assemblyName;
        var directory = Path.GetDirectoryName(typeof(EditorStartup).Assembly.Location)!;
        m_path = Path.Combine(directory, assemblyName + ".dll");
        try
        {
            m_edit = Load(File.ReadAllBytes(m_path));
        }
        catch (Exception error)
        {
            Log.Error($"Could not load the initial game script assembly '{m_path}': {error}", "Script Reload");
        }
    }

    protected override Assembly ResolveScriptAssembly(string simpleName)
    {
        if (!simpleName.Equals(m_assemblyName, StringComparison.OrdinalIgnoreCase))
        {
            return base.ResolveScriptAssembly(simpleName);
        }

        var version = m_isCloningPlay ? m_play : m_candidate ?? m_edit;
        return version?.Assembly ?? throw new InvalidOperationException($"No valid game script assembly '{m_path}'.");
    }

    public override bool ManageSession(ScriptSessionOperation operation)
    {
        switch (operation)
        {
        case ScriptSessionOperation.SupportsReload:
            return true;
        case ScriptSessionOperation.PrepareRefresh:
            var image = File.ReadAllBytes(m_path);
            if (m_edit is not null && image.AsSpan().SequenceEqual(m_edit.Image))
            {
                return false;
            }
            m_candidate = Load(image);
            return true;
        case ScriptSessionOperation.CommitRefresh:
            if (m_candidate is { } candidate)
            {
                var previous = m_edit;
                m_edit = candidate;
                m_candidate = null;
                Retire(previous);
            }
            break;
        case ScriptSessionOperation.DiscardRefresh:
            var discarded = m_candidate;
            m_candidate = null;
            if (discarded is not null)
            {
                Log.Warning($"Discarding '{m_assemblyName}' version {discarded.Id} after scene refresh failed.", "Script Reload");
            }
            Retire(discarded);
            break;
        case ScriptSessionOperation.BeginPlay:
            m_play = m_edit is { } edit ? Load(edit.Image) : null;
            m_isCloningPlay = true;
            break;
        case ScriptSessionOperation.FinishPlayClone:
            m_isCloningPlay = false;
            break;
        case ScriptSessionOperation.EndPlay:
            var finished = m_play;
            m_play = null;
            m_isCloningPlay = false;
            Retire(finished);
            break;
        default:
            throw new ArgumentOutOfRangeException(nameof(operation));
        }
        return false;
    }

    private ScriptVersion Load(byte[] image)
    {
        var id = Convert.ToHexString(SHA256.HashData(image).AsSpan(0, 8));
        var context = new GameScriptContext($"{m_assemblyName}/{id}", base.ResolveScriptAssembly);
        try
        {
            using var stream = new MemoryStream(image, writable: false);
            var assembly = context.LoadFromStream(stream);
            if (!string.Equals(assembly.GetName().Name, m_assemblyName, StringComparison.OrdinalIgnoreCase))
            {
                throw new InvalidDataException($"Expected assembly '{m_assemblyName}', got '{assembly.FullName}'.");
            }
            _ = assembly.GetTypes();
            return new(image, assembly, context, id);
        }
        catch (Exception error)
        {
            Unload(context);
            throw new InvalidDataException($"Could not load '{m_path}' version {id}.", error);
        }
    }

    private static void Retire(ScriptVersion? version)
    {
        if (version is not null)
        {
            Unload(version.Context);
        }
    }

    private static void Unload(AssemblyLoadContext context)
    {
        try
        {
            context.Unload();
        }
        catch (Exception error)
        {
            Log.Error($"Game script unload callback failed for '{context.Name}': {error}", "Script Reload");
        }
    }

    private sealed record ScriptVersion(byte[] Image, Assembly Assembly, AssemblyLoadContext Context, string Id);

    private sealed class GameScriptContext(string name, Func<string, Assembly> resolveHost) : AssemblyLoadContext(name, isCollectible: true)
    {
        protected override Assembly? Load(AssemblyName assemblyName)
        {
            try
            {
                return resolveHost(assemblyName.Name!);
            }
            catch (FileNotFoundException)
            {
                return null;
            }
        }
    }
}
