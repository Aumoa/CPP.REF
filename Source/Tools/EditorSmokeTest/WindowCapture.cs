using System.Buffers.Binary;
using System.IO.Compression;
using System.Text;

namespace EditorSmokeTest;

internal sealed record WindowCapture(int Width, int Height, byte[] Pixels)
{
    public bool HasExpectedFrame()
    {
        // Background samples stay outside the transformed triangle at every tested extent.
        foreach (var point in new[]
        {
            (0.1, 0.1), (0.9, 0.1), (0.1, 0.9), (0.9, 0.9), (0.5, 0.85),
        })
        {
            var index = PixelIndex(point.Item1, point.Item2);
            var green = Width < 1000 ? Pixels[index + 1] >= 220 : Pixels[index + 1] <= 32;
            if (Pixels[index] > 32 || !green || Pixels[index + 2] < 220)
            {
                return false;
            }
        }

        // Barycentric interior samples verify orientation, interpolation and the CPU TRS matrix.
        // Transformed NDC vertices are (0.1,0.57), (0.62,-0.47), (-0.42,-0.47).
        for (var dominant = 0; dominant < 3; ++dominant)
        {
            var weights = new[]
            {
                0.1, 0.1, 0.1,
            };
            weights[dominant] = 0.8;
            var x = 0.55 * weights[0] + 0.81 * weights[1] + 0.29 * weights[2];
            var y = 0.215 * weights[0] + 0.735 * weights[1] + 0.735 * weights[2];
            var index = PixelIndex(x, y);
            for (var channel = 0; channel < 3; ++channel)
            {
                if (Math.Abs(Pixels[index + channel] - 255 * weights[channel]) > 20)
                {
                    return false;
                }
            }
        }

        var center = PixelIndex(0.55, (0.215 + 0.735 + 0.735) / 3);
        return Enumerable.Range(0, 3).All(channel => Math.Abs(Pixels[center + channel] - 85) <= 20);
    }

    private int PixelIndex(double x, double y) =>
        (Math.Clamp((int)(Height * y), 0, Height - 1) * Width + Math.Clamp((int)(Width * x), 0, Width - 1)) * 3;

    public void Save(string path)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        using var file = File.Create(path);
        file.Write(new byte[]
        {
            137, 80, 78, 71, 13, 10, 26, 10
        });
        var header = new byte[13];
        BinaryPrimitives.WriteInt32BigEndian(header, Width);
        BinaryPrimitives.WriteInt32BigEndian(header.AsSpan(4), Height);
        header[8] = 8;
        header[9] = 2;
        Chunk(file, "IHDR", header);
        using var compressed = new MemoryStream();
        using (var zlib = new ZLibStream(compressed, CompressionLevel.Fastest, leaveOpen: true))
        {
            for (var y = 0; y < Height; y++)
            {
                zlib.WriteByte(0);
                zlib.Write(Pixels, y * Width * 3, Width * 3);
            }
        }

        Chunk(file, "IDAT", compressed.ToArray());
        Chunk(file, "IEND", []);
    }

    private static void Chunk(Stream stream, string type, byte[] data)
    {
        var bytes = Encoding.ASCII.GetBytes(type).Concat(data).ToArray();
        Span<byte> length = stackalloc byte[4];
        BinaryPrimitives.WriteInt32BigEndian(length, data.Length);
        stream.Write(length);
        stream.Write(bytes);
        uint crc = 0xffffffff;
        foreach (var value in bytes)
        {
            crc ^= value;
            for (var bit = 0; bit < 8; bit++)
            {
                crc = (crc >> 1) ^ ((crc & 1) == 0 ? 0 : 0xedb88320u);
            }
        }

        BinaryPrimitives.WriteUInt32BigEndian(length, ~crc);
        stream.Write(length);
    }
}
