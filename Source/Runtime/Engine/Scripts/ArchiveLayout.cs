using System.Text;

namespace libe;

internal sealed record ArchiveLayout(byte Kind, byte Width, string Name, ArchiveSlot[] Fields)
{
    public ulong Identity
    {
        get
        {
            var hash = 14695981039346656037UL;
            void Byte(byte value) => hash = unchecked((hash ^ value) * 1099511628211UL);
            void Text(string text)
            {
                foreach (var value in Encoding.UTF8.GetBytes(text))
                {
                    Byte(value);
                }
                Byte(0);
            }
            Byte(Kind);
            Byte(Width);
            Text(Name);
            for (var shift = 0; shift < 32; shift += 8)
            {
                Byte((byte)((uint)Fields.Length >> shift));
            }
            foreach (var slot in Fields)
            {
                Text(slot.Key);
                var identity = slot.Value.Identity;
                for (var shift = 0; shift < 64; shift += 8)
                {
                    Byte((byte)(identity >> shift));
                }
            }
            return hash;
        }
    }

    internal const string SceneMetadataKey = "libe.SceneProperties";

    internal void WriteDescriptor(BinaryWriter writer)
    {
        writer.Write(Kind);
        writer.Write(Width);
        WriteDescriptorText(writer, Name);
        writer.Write(checked((uint)Fields.Length));
        foreach (var field in Fields)
        {
            WriteDescriptorText(writer, field.Key);
            field.Value.WriteDescriptor(writer);
        }
    }

    internal static ArchiveLayout ReadDescriptor(BinaryReader reader, int depth = 0)
    {
        var kind = reader.ReadByte();
        var width = reader.ReadByte();
        var name = ReadDescriptorText(reader);
        var count = checked((int)reader.ReadUInt32());
        if (depth >= 32 || count > (reader.BaseStream.Length - reader.BaseStream.Position) / 14)
        {
            throw new InvalidDataException("Truncated archive schema descriptor.");
        }

        var fields = new ArchiveSlot[count];
        for (var index = 0; index < fields.Length; index++)
        {
            fields[index] = new(ReadDescriptorText(reader), ReadDescriptor(reader, depth + 1));
        }
        return new(kind, width, name, fields);
    }

    private static void WriteDescriptorText(BinaryWriter writer, string text)
    {
        var bytes = Encoding.UTF8.GetBytes(text);
        writer.Write(checked((uint)bytes.Length));
        writer.Write(bytes);
    }

    private static string ReadDescriptorText(BinaryReader reader)
    {
        var length = checked((int)reader.ReadUInt32());
        if (length > reader.BaseStream.Length - reader.BaseStream.Position)
        {
            throw new InvalidDataException("Truncated archive schema name.");
        }
        return Encoding.UTF8.GetString(reader.ReadBytes(length));
    }

    internal static void WriteString(BinaryWriter writer, string text)
    {
        writer.Write((ulong)text.Length);
        foreach (var unit in text)
        {
            writer.Write((ushort)unit);
        }
    }

    internal static string ReadString(BinaryReader reader)
    {
        var length = reader.ReadUInt64();
        if (length > (ulong)(reader.BaseStream.Length - reader.BaseStream.Position) / 2 || length > 16 * 1024 * 1024)
        {
            throw new InvalidDataException("Invalid archive string length.");
        }

        return string.Create((int)length, reader, static (span, input) =>
        {
            foreach (ref var unit in span)
            {
                unit = (char)input.ReadUInt16();
            }
        });
    }

    public static ArchiveLayout Record(string name, params ArchiveSlot[] fields) => new(5, 0, name, fields);
    public static ArchiveLayout Scalar(byte kind, byte width) => new(kind, width, "", []);
}

internal sealed record ArchiveSlot(string Key, ArchiveLayout Value, string? FormerlySerializedAs = null);
