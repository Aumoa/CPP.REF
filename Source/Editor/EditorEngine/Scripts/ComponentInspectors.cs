using System.Reflection;
using System.Runtime.Loader;

namespace libe;

/// <summary>Associates a custom Inspector with a native or C# Component type.</summary>
[AttributeUsage(AttributeTargets.Class, Inherited = false)]
public sealed class CustomComponentInspectorAttribute(Type componentType) : Attribute
{
    public Type ComponentType { get; } = componentType;
}

/// <summary>Builds the Properties section for one Component.</summary>
public abstract class ComponentInspector
{
    public abstract void Build(ComponentInspectorLayout layout);
}

/// <summary>Describes a component Inspector during its Build callback.</summary>
public sealed class ComponentInspectorLayout
{
    private readonly ComponentInspectorStartup.SelectionBridge m_bridge;

    internal ComponentInspectorLayout(ComponentInspectorStartup.SelectionBridge bridge, Component target)
    {
        m_bridge = bridge;
        Target = target;
    }

    public Component Target { get; }

    /// <summary>Draws the native Inspector and the fields marked with PropertyAttribute.</summary>
    public void DrawDefault() => m_bridge.DrawDefault(Target);

    public void AddHeading(string label) => m_bridge.AddHeading(label);

    public void AddProperty(string label, Func<bool> read, Action<bool> write) =>
        AddBits(label, FieldKind.Boolean, () => read() ? 1 : 0, bits => write(bits != 0));

    public void AddProperty(string label, Func<int> read, Action<int> write) =>
        AddBits(label, FieldKind.Integer, read, write);

    public void AddProperty(string label, Func<float> read, Action<float> write) =>
        AddBits(label, FieldKind.Float, () => BitConverter.SingleToInt32Bits(read()),
            bits => write(BitConverter.Int32BitsToSingle(bits)));

    public void AddProperty(string label, Func<string> read, Action<string> write)
    {
        var field = new TextValue(read, write);
        Add(label, FieldKind.Text, field);
    }

    private enum FieldKind
    {
        Boolean,
        Integer,
        Float,
        Text,
    }

    private void AddBits(string label, FieldKind kind, Func<int> read, Action<int> write) =>
        Add(label, kind, new ScalarValue(read, write));

    private void Add(string label, FieldKind kind, InspectorScriptValue value)
    {
        try
        {
            m_bridge.AddField(label, (int)kind, value);
        }
        catch
        {
            value.Dispose();
            throw;
        }
    }

    private sealed class ScalarValue(Func<int> read, Action<int> write) : InspectorScriptValue
    {
        public override int ReadBits() => read();
        public override void WriteBits(int bits) => write(bits);
    }

    private sealed class TextValue(Func<string> read, Action<string> write) : InspectorScriptValue
    {
        public override void ReadText() => SubmitText(read() ?? string.Empty);
        public override void WriteText(string text) => write(text);
    }
}

internal static class ComponentInspectorStartup
{
    internal static void Install(EditorWorkspace workspace)
    {
        var entry = typeof(ComponentInspectorStartup).Assembly;
        var context = AssemblyLoadContext.GetLoadContext(entry)!;
        var directory = Path.GetDirectoryName(entry.Location)!;
        var inspectors = new Dictionary<Type, ComponentInspector>();

        foreach (var metadata in entry.GetCustomAttributes<AssemblyMetadataAttribute>())
        {
            if (metadata.Key != "libe.ScriptAssembly" || metadata.Value is not { } name)
            {
                continue;
            }

            Assembly assembly;
            try
            {
                assembly = context.LoadFromAssemblyName(new AssemblyName(name));
            }
            catch (FileNotFoundException)
            {
                assembly = context.LoadFromAssemblyPath(Path.Combine(directory, name + ".dll"));
            }
            foreach (var type in assembly.GetTypes())
            {
                var declaration = type.GetCustomAttribute<CustomComponentInspectorAttribute>();
                if (declaration is null)
                {
                    continue;
                }

                if (!typeof(Component).IsAssignableFrom(declaration.ComponentType) ||
                    !typeof(ComponentInspector).IsAssignableFrom(type) || type.IsAbstract || type.ContainsGenericParameters)
                {
                    throw new InvalidOperationException($"{type} must be a concrete Inspector for a Component type.");
                }

                var inspector = (ComponentInspector)Activator.CreateInstance(type, nonPublic: true)!;
                if (!inspectors.TryAdd(declaration.ComponentType, inspector))
                {
                    throw new InvalidOperationException($"Multiple managed Inspectors target {declaration.ComponentType}.");
                }
            }
        }

        // Native owns this proxy through the workspace; disposing it would destroy the CLR peer.
        workspace.SetComponentInspectorBridge(new SelectionBridge(inspectors));
    }

    internal sealed class SelectionBridge(Dictionary<Type, ComponentInspector> inspectors) : ScriptComponentInspectorBridge
    {
        private readonly Dictionary<Type, Member[]> m_members = new();

        public override bool BuildInspector()
        {
            var component = GetTarget();
            if (component is null)
            {
                return false;
            }

            var layout = new ComponentInspectorLayout(this, component);
            for (var type = component.GetType(); type is not null; type = type.BaseType)
            {
                if (inspectors.TryGetValue(type, out var inspector))
                {
                    inspector.Build(layout);
                    return true;
                }
            }

            if (GetMembers(component.GetType()).Length == 0)
            {
                return false;
            }

            layout.DrawDefault();
            return true;
        }

        internal void DrawDefault(Component component)
        {
            DrawNativeInspector();
            var layout = new ComponentInspectorLayout(this, component);
            foreach (var member in GetMembers(component.GetType()))
            {
                member.Draw(layout, component);
            }
        }

        private Member[] GetMembers(Type type)
        {
            if (m_members.TryGetValue(type, out var existing))
            {
                return existing;
            }

            const BindingFlags flags = BindingFlags.Instance | BindingFlags.Public |
                BindingFlags.NonPublic | BindingFlags.DeclaredOnly;
            var hierarchy = new Stack<Type>();
            for (var current = type; current is not null && typeof(Component).IsAssignableFrom(current);
                current = current.BaseType)
            {
                hierarchy.Push(current);
            }

            var members = new List<Member>();
            foreach (var current in hierarchy)
            {
                foreach (var member in current.GetMembers(flags).OrderBy(member => member.MetadataToken))
                {
                    if (!member.IsDefined(typeof(PropertyAttribute), inherit: false))
                    {
                        continue;
                    }

                    switch (member)
                    {
                    case FieldInfo field when !field.IsInitOnly:
                        members.Add(new Member(Label(field.Name), field.FieldType, field.GetValue, field.SetValue));
                        break;
                    case PropertyInfo property when property.GetMethod is not null && property.SetMethod is not null &&
                        property.GetIndexParameters().Length == 0:
                        members.Add(new Member(Label(property.Name), property.PropertyType, property.GetValue, property.SetValue));
                        break;
                    }
                }
            }

            var result = members.ToArray();
            m_members.Add(type, result);
            return result;
        }

        private static string Label(string name)
        {
            if (name.StartsWith("m_", StringComparison.Ordinal))
            {
                name = name[2..];
            }

            var result = new System.Text.StringBuilder();
            foreach (var character in name)
            {
                if (result.Length > 0 && char.IsUpper(character) && char.IsLower(result[^1]))
                {
                    result.Append(' ');
                }

                result.Append(result.Length == 0 ? char.ToUpperInvariant(character) : character == '_' ? ' ' : character);
            }
            return result.ToString();
        }

        private sealed record Member(string Label, Type Type, Func<object, object?> Read, Action<object, object?> Write)
        {
            public void Draw(ComponentInspectorLayout layout, Component target)
            {
                if (Type == typeof(bool))
                {
                    layout.AddProperty(Label, () => (bool)Read(target)!, value => Write(target, value));
                }
                else if (Type == typeof(int))
                {
                    layout.AddProperty(Label, () => (int)Read(target)!, value => Write(target, value));
                }
                else if (Type == typeof(float))
                {
                    layout.AddProperty(Label, () => (float)Read(target)!, value => Write(target, value));
                }
                else if (Type == typeof(string))
                {
                    layout.AddProperty(Label, () => (string?)Read(target) ?? string.Empty, value => Write(target, value));
                }
                else
                {
                    layout.AddHeading($"{Label} (no drawer)");
                }
            }
        }
    }
}
