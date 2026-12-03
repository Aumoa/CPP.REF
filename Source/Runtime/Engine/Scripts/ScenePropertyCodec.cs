using System.Globalization;
using System.Reflection;
using ClrType = System.Type;

namespace libe;

internal sealed class ScenePropertyCodec
{
    private readonly Record m_root;
    private readonly ulong m_identity;

    private ScenePropertyCodec(ClrType type, byte[] descriptor)
    {
        Descriptor = descriptor;
        using var input = new BinaryReader(new MemoryStream(descriptor, writable: false));
        var layout = ArchiveLayout.ReadDescriptor(input);
        m_identity = layout.Identity;
        m_root = new Record(layout, type);
    }

    internal byte[] Descriptor { get; }

    internal static ScenePropertyCodec? Find(ClrType type)
    {
        var prefix = type.FullName + "\n";
        foreach (var metadata in type.Assembly.GetCustomAttributes<AssemblyMetadataAttribute>())
        {
            if (metadata.Key == ArchiveLayout.SceneMetadataKey &&
                metadata.Value is { } value && value.StartsWith(prefix, StringComparison.Ordinal))
            {
                return new(type, Convert.FromBase64String(value[prefix.Length..]));
            }
        }
        return null;
    }

    internal byte[] Capture(Actor actor)
    {
        using var data = new MemoryStream();
        using var output = new BinaryWriter(data);
        output.Write("LRA2"u8);
        output.Write(m_identity);
        m_root.Write(output, actor);
        return data.ToArray();
    }

    internal void Restore(Actor actor, byte[] bytes, bool sparse)
    {
        using var input = new BinaryReader(new MemoryStream(bytes, writable: false));
        if (!sparse && (!input.ReadBytes(4).AsSpan().SequenceEqual("LRA2"u8) || input.ReadUInt64() != m_identity))
        {
            throw new InvalidDataException($"Script Actor property schema mismatch for {actor.GetType()}. Recook the scene.");
        }
        m_root.Read(input, actor, sparse);
        if (input.BaseStream.Position != input.BaseStream.Length)
        {
            throw new InvalidDataException("Trailing Script Actor property data.");
        }
    }

    private sealed class Record
    {
        private readonly Member[] m_members;

        internal Record(ArchiveLayout layout, ClrType type)
        {
            var candidates = new Dictionary<string, MemberInfo>(StringComparer.Ordinal);
            const BindingFlags flags = BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.DeclaredOnly;
            for (var owner = type; owner is not null && owner != typeof(Actor); owner = owner.BaseType)
            {
                foreach (var member in owner.GetMembers(flags))
                {
                    if (member.IsDefined(typeof(PropertyAttribute), inherit: false))
                    {
                        candidates.Add(member.Name, member);
                    }
                }
            }
            m_members = layout.Fields.Select(slot => new Member(candidates[slot.Key], slot.Value)).ToArray();
        }

        internal void Write(BinaryWriter output, object value)
        {
            foreach (var member in m_members)
            {
                member.Write(output, value);
            }
        }

        internal void Read(BinaryReader input, object value, bool sparse)
        {
            foreach (var member in m_members)
            {
                if (!sparse || ReadBoolean(input))
                {
                    member.Read(input, value, sparse);
                }
            }
        }
    }

    private sealed class Member
    {
        private readonly MemberInfo m_member;
        private readonly ClrType m_type;
        private readonly TypeCode m_scalar;
        private readonly Record? m_record;

        internal Member(MemberInfo member, ArchiveLayout layout)
        {
            m_member = member;
            m_type = member is FieldInfo field ? field.FieldType : ((PropertyInfo)member).PropertyType;
            m_scalar = ClrType.GetTypeCode(m_type);
            m_record = layout.Kind == 5 ? new Record(layout, m_type) : null;
        }

        private object Get(object owner) => (m_member is FieldInfo field ? field.GetValue(owner) :
            ((PropertyInfo)m_member).GetValue(owner)) ?? throw new InvalidDataException($"Scene property '{m_member.Name}' is null.");

        internal void Write(BinaryWriter output, object owner)
        {
            var value = Get(owner);
            if (m_record is not null)
            {
                m_record.Write(output, value);
                return;
            }
            if (m_type.IsEnum)
            {
                value = Convert.ChangeType(value, m_scalar, CultureInfo.InvariantCulture);
            }
            switch (value)
            {
            case bool boolean:
                output.Write(boolean);
                break;
            case string text:
                ArchiveLayout.WriteString(output, text);
                break;
            case sbyte signed8:
                output.Write(signed8);
                break;
            case short signed16:
                output.Write(signed16);
                break;
            case int signed32:
                output.Write(signed32);
                break;
            case long signed64:
                output.Write(signed64);
                break;
            case byte unsigned8:
                output.Write(unsigned8);
                break;
            case ushort unsigned16:
                output.Write(unsigned16);
                break;
            case uint unsigned32:
                output.Write(unsigned32);
                break;
            case ulong unsigned64:
                output.Write(unsigned64);
                break;
            case float single:
                output.Write(single);
                break;
            case double real:
                output.Write(real);
                break;
            default:
                throw new InvalidDataException($"Unsupported scene property '{m_member.Name}'.");
            }
        }

        internal void Read(BinaryReader input, object owner, bool sparse)
        {
            object value;
            if (m_record is not null)
            {
                // Start from the current value so unmarked and absent YAML members keep their defaults.
                value = Get(owner);
                m_record.Read(input, value, sparse);
            }
            else
            {
                value = m_scalar switch
                {
                    TypeCode.Boolean => ReadBoolean(input),
                    TypeCode.String => ArchiveLayout.ReadString(input),
                    TypeCode.SByte => input.ReadSByte(),
                    TypeCode.Int16 => input.ReadInt16(),
                    TypeCode.Int32 => input.ReadInt32(),
                    TypeCode.Int64 => input.ReadInt64(),
                    TypeCode.Byte => input.ReadByte(),
                    TypeCode.UInt16 => input.ReadUInt16(),
                    TypeCode.UInt32 => input.ReadUInt32(),
                    TypeCode.UInt64 => input.ReadUInt64(),
                    TypeCode.Single => input.ReadSingle(),
                    TypeCode.Double => input.ReadDouble(),
                    _ => throw new InvalidDataException($"Unsupported scene property '{m_member.Name}'."),
                };
                if (m_type.IsEnum)
                {
                    value = Enum.ToObject(m_type, value);
                }
            }
            if (m_member is FieldInfo field)
            {
                field.SetValue(owner, value);
            }
            else
            {
                ((PropertyInfo)m_member).SetValue(owner, value);
            }
        }
    }

    private static bool ReadBoolean(BinaryReader input) => input.ReadByte() switch
    {
        0 => false,
        1 => true,
        _ => throw new InvalidDataException("Invalid scene property boolean."),
    };
}
