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

    public bool HasDefaultPaneWidths()
    {
        if (!TryGetSplitters(out var handles))
        {
            return false;
        }

        const int handleWidth = 8;
        var outlinerWidth = (Width - handleWidth) * 0.26;
        var propertiesWidth = (Width - 2 * handleWidth - outlinerWidth) * 0.35;
        return Math.Abs(handles.Left - outlinerWidth) <= 1 &&
            Math.Abs(Width - handles.Right - handleWidth - propertiesWidth) <= 1;
    }

    public bool HasEmptyWorkspace()
    {
        const int viewportTop = 30;
        if (Width < 320 || Height < 200 || !TryGetSplitters(out var splitters))
        {
            return false;
        }

        var left = splitters.Left + 8;
        var right = splitters.Right;
        var viewportWidth = right - left;
        var viewportHeight = Height - viewportTop;
        if (viewportWidth < 120 || splitters.Left < 60 || Width - right < 60)
        {
            return false;
        }

        // Each dock pane has a caption in its selected tab with a darker strip beside it.
        foreach (var pane in new[]
        {
            (0, splitters.Left), (left, right), (right + 8, Width),
        })
        {
            var selectedTab = (5 * Width + pane.Item1 + 4) * 3;
            var strip = (5 * Width + pane.Item2 - 4) * 3;
            var accent = ((viewportTop - 1) * Width + pane.Item1 + 4) * 3;
            var ink = false;
            for (var y = 5; y < viewportTop - 1 && !ink; ++y)
            {
                for (var x = pane.Item1 + 12; x < Math.Min(pane.Item1 + 82, pane.Item2); ++x)
                {
                    ink |= Pixels[(y * Width + x) * 3] > 128;
                }
            }

            if (!ink || Pixels[selectedTab] < Pixels[strip] + 24 || Pixels[accent + 2] < 170)
            {
                return false;
            }
        }

        var scene = ((Height - 20) * Width + 12) * 3;
        var properties = ((Height - 20) * Width + Width - 12) * 3;
        if (Pixels[scene] is < 32 or > 58 || Pixels[properties] is < 32 or > 58)
        {
            return false;
        }

        // Leave the compositor's rounded window corners outside the sampled area.
        const int edgeInset = 12;
        for (var y = viewportTop; y < Height - edgeInset; ++y)
        {
            var viewport = Pixels.AsSpan((y * Width + left) * 3, viewportWidth * 3);
            var outliner = Pixels.AsSpan((y * Width + edgeInset) * 3, (splitters.Left - edgeInset) * 3);
            if (viewport.IndexOfAnyExceptInRange((byte)0, (byte)8) >= 0 ||
                outliner.IndexOfAnyExceptInRange((byte)32, (byte)58) >= 0)
            {
                return false;
            }
        }

        return true;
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
