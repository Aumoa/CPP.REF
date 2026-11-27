using System.Buffers.Binary;
using System.IO.Compression;
using System.Text;

namespace EditorSmokeTest;

internal sealed record WindowCapture(int Width, int Height, byte[] Pixels)
{
    public bool TryGetSplitters(out (int Left, int Right) splitters)
    {
        splitters = default;
        var left = -1;
        var y = Height - 8;
        if (y < 36)
        {
            return false;
        }

        for (var x = 0; x + 7 < Width; ++x)
        {
            var pixel = (y * Width + x) * 3;
            if (Pixels[pixel] is < 108 or > 128 ||
                Pixels[pixel + 1] is < 108 or > 128 || Pixels[pixel + 2] is < 108 or > 128)
            {
                continue;
            }

            if (left < 0)
            {
                left = x;
                x += 7;
            }
            else
            {
                splitters = (left, x);
                return true;
            }
        }

        return false;
    }

    public bool HasExpectedFrame()
    {
        const int toolbarHeight = 36;
        if (Width < 320 || Height < 200 || !TryGetSplitters(out var splitters))
        {
            return false;
        }

        var left = splitters.Left + 8;
        var right = splitters.Right;
        var viewportWidth = right - left;
        var viewportHeight = Height - toolbarHeight;
        if (viewportWidth < 120 || splitters.Left < 60 || Width - right < 60)
        {
            return false;
        }

        int ViewportPixel(double x, double y) =>
            ((toolbarHeight + (int)(viewportHeight * y)) * Width + left + (int)(viewportWidth * x)) * 3;

        // Toolbar and both side panels are visibly filled. The viewport keeps its black clear.
        var toolbar = (8 * Width + Width / 2) * 3;
        var scene = ((Height - 20) * Width + 12) * 3;
        var details = ((Height - 20) * Width + Width - 12) * 3;
        if (Pixels[toolbar] is < 55 or > 80 ||
            Pixels[scene] is < 32 or > 58 || Pixels[details] is < 32 or > 58)
        {
            return false;
        }

        foreach (var point in new[]
        {
            (0.1, 0.1), (0.9, 0.2), (0.1, 0.9), (0.9, 0.9), (0.5, 0.85),
        })
        {
            var index = ViewportPixel(point.Item1, point.Item2);
            if (Pixels[index] > 8 || Pixels[index + 1] > 8 || Pixels[index + 2] > 8)
            {
                return false;
            }
        }

        var whitePixels = 0;
        var numericRows = 0;
        var rightmost = 0;
        var topmost = Height;
        for (var y = toolbarHeight; y < toolbarHeight + 56; ++y)
        {
            var hasNumericInk = false;
            for (var x = Math.Max(left, right - 180); x < right; ++x)
            {
                var pixel = (y * Width + x) * 3;
                if (Pixels[pixel] > 128 && Pixels[pixel + 1] > 128 && Pixels[pixel + 2] > 128)
                {
                    ++whitePixels;
                    rightmost = Math.Max(rightmost, x);
                    topmost = Math.Min(topmost, y);
                    hasNumericInk |= x >= right - 29;
                }
            }
            if (hasNumericInk)
            {
                ++numericRows;
            }
        }
        // At 16px, numeric ink is taller than the initial "--" placeholder. Check only the suffix
        // so the preceding S cannot satisfy readiness. Also verify the right/top margin.
        if (whitePixels < 60 || numericRows < 7 || topmost < toolbarHeight + 16 ||
            topmost > toolbarHeight + 30 || rightmost < right - 28 || rightmost > right - 12)
        {
            return false;
        }

        // Camera at (0.2,0.1,1), vertical FOV 90 degrees, looking down -Z.
        // Independent analytic projection checks model * view * projection and resize aspect.
        var aspect = (double)viewportWidth / viewportHeight;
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
            var index = ViewportPixel(x, y);
            for (var channel = 0; channel < 3; ++channel)
            {
                if (Math.Abs(Pixels[index + channel] - ToSrgb(weights[channel])) > 20)
                {
                    return false;
                }
            }
        }

        var center = ViewportPixel((topX + rightX + leftX) / 3, (0.265 + 0.785 + 0.785) / 3);
        return Enumerable.Range(0, 3).All(channel => Math.Abs(Pixels[center + channel] - ToSrgb(1.0 / 3)) <= 20);
    }

    private static double ToSrgb(double linear)
    {
        return 255 * (linear <= 0.0031308 ? 12.92 * linear : 1.055 * Math.Pow(linear, 1.0 / 2.4) - 0.055);
    }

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
