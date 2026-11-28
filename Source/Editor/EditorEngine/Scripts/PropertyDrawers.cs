using System.Reflection;

namespace libe;

internal readonly record struct ActorProperty<T>(int Id);

internal static class ActorProperties
{
    // Matches the native ActorInspector property definitions.
    public static readonly ActorProperty<Transformf> Transform = new(0);
    public static readonly ActorProperty<string> Name = new(1);
    public static readonly ActorProperty<bool> Active = new(2);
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
