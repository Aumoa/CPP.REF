using System.Text;
using YamlDotNet.RepresentationModel;

namespace BuildTool.Execution;

// Matches Assets.ParseAssetDocument: bounded LBA1 tree, UTF-8 scalars and LE uint32 lengths.
internal static class BinaryAssetDocument
{
    public static byte[] Compile(string source)
    {
        if (new FileInfo(source).Length > 32 * 1024 * 1024)
        {
            throw new InvalidDataException($"Asset document exceeds the size limit: {source}");
        }
        var yaml = new YamlStream();
        using (var reader = File.OpenText(source))
        {
            yaml.Load(reader);
        }
        if (yaml.Documents.Count != 1)
        {
            throw new InvalidDataException($"Expected one asset document: {source}");
        }
        using var stream = new MemoryStream();
        using var writer = new BinaryWriter(stream, new UTF8Encoding(false, true), leaveOpen: true);
        writer.Write("LBA1"u8);
        void Write(YamlNode node, int depth)
        {
            if (depth == 12 || !node.Anchor.IsEmpty || !node.Tag.IsEmpty)
            {
                throw new InvalidDataException($"Unsupported asset nesting, anchor or tag: {source}");
            }
            switch (node)
            {
                case YamlScalarNode scalar:
                    var bytes = Encoding.UTF8.GetBytes(scalar.Value ?? "");
                    writer.Write((byte)0);
                    writer.Write((uint)bytes.Length);
                    writer.Write(bytes);
                    break;
                case YamlMappingNode mapping:
                    writer.Write((byte)1);
                    writer.Write(checked((uint)mapping.Children.Count * 2));
                    foreach (var (key, value) in mapping.Children)
                    {
                        if (key is not YamlScalarNode)
                        {
                            throw new InvalidDataException($"Asset mapping keys must be scalar: {source}");
                        }
                        Write(key, depth + 1);
                        Write(value, depth + 1);
                    }
                    break;
                case YamlSequenceNode sequence:
                    writer.Write((byte)2);
                    writer.Write((uint)sequence.Children.Count);
                    foreach (var child in sequence.Children)
                    {
                        Write(child, depth + 1);
                    }
                    break;
                default:
                    throw new InvalidDataException($"Unsupported asset value: {source}");
            }
            if (stream.Length > 32 * 1024 * 1024)
            {
                throw new InvalidDataException($"Compiled asset exceeds the size limit: {source}");
            }
        }
        Write(yaml.Documents[0].RootNode, 0);
        return stream.ToArray();
    }
}
