using System.Reflection;

namespace libe;

/// <summary>Base of automatically discovered drawers for C# Inspector properties.</summary>
public abstract class ManagedPropertyDrawer
{
    internal ManagedPropertyDrawer()
    {
    }

    internal abstract Type ValueType { get; }

    internal abstract void Draw(ComponentInspectorLayout layout, string label, Func<object?> read,
        Action<object?> write);
}

/// <summary>Draws properties declared as T. A drawer instance is shared by all matching rows.</summary>
public abstract class ManagedPropertyDrawer<T> : ManagedPropertyDrawer
{
    /// <summary>Adds rows during Inspector construction. Read the current value before editing part of it.</summary>
    public abstract void Build(ComponentInspectorLayout layout, string label, Func<T> read, Action<T> write);

    internal sealed override Type ValueType => typeof(T);

    internal sealed override void Draw(ComponentInspectorLayout layout, string label, Func<object?> read,
        Action<object?> write) => Build(layout, label, () => (T)read()!, value => write(value));
}

internal sealed class ManagedPropertyDrawers
{
    private static readonly Dictionary<Type, ManagedPropertyDrawer> kDefaults = new()
    {
        [typeof(bool)] = new BuiltInDrawer<bool>((layout, label, read, write) => layout.AddProperty(label, read, write)),
        [typeof(int)] = new BuiltInDrawer<int>((layout, label, read, write) => layout.AddProperty(label, read, write)),
        [typeof(float)] = new BuiltInDrawer<float>((layout, label, read, write) => layout.AddProperty(label, read, write)),
        [typeof(string)] = new BuiltInDrawer<string>((layout, label, read, write) => layout.AddProperty(label, read, write)),
    };

    private readonly Dictionary<Type, ManagedPropertyDrawer> m_custom = new();

    internal void Discover(Type type)
    {
        if (type.IsAbstract || type.ContainsGenericParameters || !typeof(ManagedPropertyDrawer).IsAssignableFrom(type))
        {
            return;
        }

        var drawer = (ManagedPropertyDrawer)Activator.CreateInstance(type, nonPublic: true)!;
        if (!m_custom.TryAdd(drawer.ValueType, drawer))
        {
            var existing = m_custom[drawer.ValueType];
            throw new InvalidOperationException(
                $"Managed drawers {existing.GetType()} and {type} both target {drawer.ValueType}.");
        }
    }

    internal ManagedPropertyDrawer? Find(Type type) => m_custom.GetValueOrDefault(type) ?? kDefaults.GetValueOrDefault(type);

    private sealed class BuiltInDrawer<T>(Action<ComponentInspectorLayout, string, Func<T>, Action<T>> build)
        : ManagedPropertyDrawer<T>
    {
        public override void Build(ComponentInspectorLayout layout, string label, Func<T> read, Action<T> write) =>
            build(layout, label, read, write);
    }
}

internal readonly record struct ActorProperty<T>(int Id);

internal static class ActorProperties
{
    // Matches the native ActorInspector property definitions.
    public static readonly ActorProperty<Transformf> Transform = new(0);
}

internal enum ActorSelectionKind
{
    Actor,
    Camera,
}

[AttributeUsage(AttributeTargets.Class, Inherited = false)]
internal sealed class CustomPropertyDrawerAttribute(Type valueType) : Attribute
{
    public Type ValueType { get; } = valueType;
}

internal interface IPropertyDrawer
{
    void Build(InspectorDrawerLayout layout);
}

internal sealed class ActorInspectorConfiguration(EditorWorkspace workspace)
{
    private Dictionary<Type, Type>? drawers;

    public void AddProperty<T>(ActorProperty<T> property)
    {
        workspace.AddActorProperty(property.Id);
    }

    public void OverrideDrawer<T>(ActorProperty<T> property, ActorSelectionKind selectionKind)
    {
        drawers ??= DiscoverDrawers(typeof(ActorInspectorConfiguration).Assembly);
        if (!drawers.TryGetValue(typeof(T), out var drawerType))
        {
            throw new InvalidOperationException($"No managed property drawer was registered for {typeof(T)}.");
        }

        var drawer = (IPropertyDrawer)Activator.CreateInstance(drawerType, nonPublic: true)!;
        using var layout = new InspectorDrawerLayout();
        drawer.Build(layout);
        workspace.SetActorPropertyDrawer(property.Id, (int)selectionKind, layout);
    }

    private static Dictionary<Type, Type> DiscoverDrawers(Assembly assembly)
    {
        var found = new Dictionary<Type, Type>();
        foreach (var type in assembly.GetTypes())
        {
            var attribute = type.GetCustomAttribute<CustomPropertyDrawerAttribute>();
            if (attribute is null)
            {
                continue;
            }

            if (type.IsAbstract || type.ContainsGenericParameters || !typeof(IPropertyDrawer).IsAssignableFrom(type))
            {
                throw new InvalidOperationException($"{type} must be a concrete property drawer.");
            }
            if (!found.TryAdd(attribute.ValueType, type))
            {
                throw new InvalidOperationException($"Multiple managed drawers were declared for {attribute.ValueType}.");
            }
        }

        return found;
    }
}
