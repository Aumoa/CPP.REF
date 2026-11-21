using System.Buffers.Binary;
using System.IO.Compression;
using System.Text;

namespace EditorSmokeTest;

internal sealed record WindowCapture(int Width, int Height, byte[] Pixels)
{
    public bool HasExpectedFrame()
    {
        if (Width < 320 || Height < 200)
        {
            return false;
        }
        // These samples stay clear of the scene triangle and the top-right FPS overlay.
        foreach (var point in new[]
        {
            (0.1, 0.1), (0.9, 0.2), (0.1, 0.9), (0.9, 0.9), (0.5, 0.85),
        })
        {
            var index = PixelIndex(point.Item1, point.Item2);
            if (Pixels[index] > 8 || Pixels[index + 1] > 8 || Pixels[index + 2] > 8)
            {
                return false;
            }
        }

        var whitePixels = 0;
        var numericRows = 0;
        var rightmost = 0;
        var topmost = Height;
        for (var y = 0; y < 56; ++y)
        {
            var hasNumericInk = false;
            for (var x = Width - 180; x < Width; ++x)
            {
                var pixel = (y * Width + x) * 3;
                if (Pixels[pixel] > 128 && Pixels[pixel + 1] > 128 && Pixels[pixel + 2] > 128)
                {
                    ++whitePixels;
                    rightmost = Math.Max(rightmost, x);
                    topmost = Math.Min(topmost, y);
                    hasNumericInk |= x >= Width - 41;
                }
            }
            if (hasNumericInk)
            {
                ++numericRows;
            }
        }
        // A numeric suffix is taller than the initial "--" placeholder. Require a real sample,
        // plus the right/top margin after every resize, rather than merely any visible text.
        if (whitePixels < 100 || numericRows < 10 || topmost < 16 || topmost > 30 ||
            rightmost < Width - 28 || rightmost > Width - 12)
        {
            return false;
        }

        // Camera at (0.2,0.1,1), vertical FOV 90 degrees, looking down -Z.
        // Independent analytic projection checks model * view * projection and resize aspect.
        var aspect = (double)Width / Height;
        var topX = 0.5 - 0.05 / aspect;
        var rightX = 0.5 + 0.21 / aspect;
        var leftX = 0.5 - 0.31 / aspect;
        for (var dominant = 0; dominant < 3; ++dominant)
        {
            var weights = new[]
            {
                0.1, 0.1, 0.1,
            };
            weights[dominant] = 0.8;
            var x = topX * weights[0] + rightX * weights[1] + leftX * weights[2];
            var y = 0.265 * weights[0] + 0.785 * weights[1] + 0.785 * weights[2];
            var index = PixelIndex(x, y);
            for (var channel = 0; channel < 3; ++channel)
            {
                if (Math.Abs(Pixels[index + channel] - ToSrgb(weights[channel])) > 20)
                {
                    return false;
                }
            }
        }

        var center = PixelIndex((topX + rightX + leftX) / 3, (0.265 + 0.785 + 0.785) / 3);
        return Enumerable.Range(0, 3).All(channel => Math.Abs(Pixels[center + channel] - ToSrgb(1.0 / 3)) <= 20);
    }

    private static double ToSrgb(double linear)
    {
        return 255 * (linear <= 0.0031308 ? 12.92 * linear : 1.055 * Math.Pow(linear, 1.0 / 2.4) - 0.055);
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
