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

        // Four image texels enlarged with point sampling; detects channel order and UV flips.
        foreach (var sample in new[]
        {
            (X: 56, Y: 144, R: 255, G: 0, B: 0),
            (X: 104, Y: 144, R: 0, G: 255, B: 0),
            (X: 56, Y: 192, R: 0, G: 0, B: 255),
            (X: 104, Y: 192, R: 128, G: 128, B: 128),
        })
        {
            var pixel = (sample.Y * Width + sample.X) * 3;
            if (Math.Abs(Pixels[pixel] - sample.R) > 8 ||
                Math.Abs(Pixels[pixel + 1] - sample.G) > 8 ||
                Math.Abs(Pixels[pixel + 2] - sample.B) > 8)
            {
                return false;
            }
        }

        // TextBlock lays out two strings by advance and a shared baseline per line.
        // Check both halves of both lines, preventing a single glyph from satisfying the probe.
        for (var row = 0; row < 2; ++row)
        {
            for (var column = 0; column < 2; ++column)
            {
                var covered = 0;
                for (var y = 32 + row * 30; y < 62 + row * 30; ++y)
                {
                    for (var x = 320 + column * 90; x < 410 + column * 90; ++x)
                    {
                        var pixel = (y * Width + x) * 3;
                        if (Pixels[pixel] > 128 && Pixels[pixel + 1] > 128 && Pixels[pixel + 2] > 220)
                        {
                            ++covered;
                        }
                    }
                }
                if (covered < 70)
                {
                    return false;
                }
            }
        }

        // A white A at (32,256), evaluated directly from cached outlines in the pixel shader.
        // Check coverage and empty pixels so an opaque quad, a missing glyph or flipped channels fails.
        var solidGlyphPixels = 0;
        var edgeGlyphPixels = 0;
        var clearGlyphPixels = 0;
        for (var y = 256; y < 304; ++y)
        {
            for (var x = 32; x < 64; ++x)
            {
                var pixel = (y * Width + x) * 3;
                var red = Pixels[pixel];
                var green = Pixels[pixel + 1];
                var blue = Pixels[pixel + 2];
                if (red >= 240 && green >= 240 && blue >= 240)
                {
                    ++solidGlyphPixels;
                }
                else if (red > 16 && red < 239 && blue >= 240)
                {
                    ++edgeGlyphPixels;
                }
                else if (red <= 8 && blue >= 240 && (Width < 1000 ? green >= 240 : green <= 8))
                {
                    ++clearGlyphPixels;
                }
            }
        }
        if (solidGlyphPixels < 50 || edgeGlyphPixels < 10 || clearGlyphPixels < 300)
        {
            return false;
        }

        // The O must have a transparent counter and opaque strokes on both sides.
        foreach (var sample in new[]
        {
            (X: 93, Y: 280, IsWhite: false),
            (X: 82, Y: 280, IsWhite: true),
            (X: 103, Y: 280, IsWhite: true),
        })
        {
            var pixel = (sample.Y * Width + sample.X) * 3;
            if (sample.IsWhite ? Pixels[pixel] < 220 : Pixels[pixel] > 8)
            {
                return false;
            }
        }
        // Curved S and smaller A must also be present.
        foreach (var region in new[]
        {
            (X: 128, Width: 28, Height: 48, Minimum: 50),
            (X: 176, Width: 14, Height: 20, Minimum: 8),
        })
        {
            var covered = 0;
            for (var y = 256; y < 256 + region.Height; ++y)
            {
                for (var x = region.X; x < region.X + region.Width; ++x)
                {
                    if (Pixels[(y * Width + x) * 3] > 128)
                    {
                        ++covered;
                    }
                }
            }
            if (covered < region.Minimum)
            {
                return false;
            }
        }
        // Thin strips integrate to 20% coverage with either fill rule. Exact X integration
        // preserves their area even though neither strip contains a 4x4 sample position.
        foreach (var x in new[]
        {
            9, 17,
        })
        {
            for (var y = 258; y < 272; ++y)
            {
                var pixel = (y * Width + x) * 3;
                if (Math.Abs(Pixels[pixel] - ToSrgb(0.2)) > 4 || Pixels[pixel + 2] < 248)
                {
                    return false;
                }
            }
        }

        // Every A/O/S comparison cell must draw. Size rows: 12, 16, 24px;
        // unhinted left, hinted right. Each pair must visibly differ without forcing
        // a particular hinting preference or treating hinting as synthetic bolding.
        for (var row = 0; row < 3; ++row)
        {
            for (var column = 0; column < 3; ++column)
            {
                var leftCoverage = 0;
                var rightCoverage = 0;
                var difference = 0;
                for (var y = 320 + row * 32; y < 350 + row * 32; ++y)
                {
                    for (var dx = 0; dx < 24; ++dx)
                    {
                        var left = Pixels[(y * Width + 32 + column * 40 + dx) * 3];
                        var right = Pixels[(y * Width + 192 + column * 40 + dx) * 3];
                        leftCoverage += left;
                        rightCoverage += right;
                        difference += Math.Abs(left - right);
                    }
                }
                if (leftCoverage < 300 || rightCoverage < 300 || difference < 30)
                {
                    return false;
                }
            }
        }

        // Cropping at the right edge must preserve the full glyph's scale and curvature.
        for (var y = 256; y < 304; ++y)
        {
            for (var x = 0; x < 18; ++x)
            {
                for (var channel = 0; channel < 3; ++channel)
                {
                    var full = Pixels[(y * Width + 80 + x) * 3 + channel];
                    var clipped = Pixels[(y * Width + Width - 18 + x) * 3 + channel];
                    if (Math.Abs(full - clipped) > 20)
                    {
                        return false;
                    }
                }
            }
        }

        // The opaque yellow Slate block overlaps the triangle and follows the drawable size.
        var blockX = Width / 2 + 10;
        var blockY = Math.Max(0, Height / 2 - 60) + 10;
        var blockIndex = (blockY * Width + blockX) * 3;
        if (Pixels[blockIndex] < 220 || Pixels[blockIndex + 1] < 220 || Pixels[blockIndex + 2] > 32)
        {
            return false;
        }

        // Straight-alpha red over the size-dependent blue/cyan clear color.
        var blended = (10 * Width + 10) * 3;
        var expectedGreen = Width < 1000 ? ToSrgb(0.5) : 0;
        if (Math.Abs(Pixels[blended] - ToSrgb(0.5)) > 8 ||
            Math.Abs(Pixels[blended + 1] - expectedGreen) > 8 || Math.Abs(Pixels[blended + 2] - ToSrgb(0.5)) > 8)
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
