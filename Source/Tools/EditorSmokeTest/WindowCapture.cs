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

    public (int X, int Y) GetPropertyFieldPoint(int row, int column, bool label = false)
    {
        var paneLeft = GetPropertiesLeft();
        var width = Width - paneLeft - 16;
        var stacked = width < 193;
        var labelWidth = stacked ? 0 : (int)Math.Min(width - 129, Math.Clamp(width * 0.34, 64, 144)) + 4;
        var fieldWidth = (width - labelWidth - 8) / 3.0;
        var componentLabelWidth = label ? 0 : (int)Math.Min(11, fieldWidth * 0.4);
        return (paneLeft + 10 + labelWidth + (int)Math.Round(column * (fieldWidth + 4)) + componentLabelWidth,
            76 + (stacked ? 22 + row * 48 : row * 26));
    }

    public bool HasActorProperties((int Row, int Column)? editing = null, bool cameraSelected = false)
    {
        bool Highlighted(int x, int y)
        {
            var pixel = (y * Width + x) * 3;
            return Pixels[pixel] is >= 48 and <= 73 && Pixels[pixel + 1] is >= 88 and <= 113 &&
                Pixels[pixel + 2] is >= 121 and <= 148;
        }

        if (Height <= 200 || !TryGetSplitters(out _) || Width - GetPropertiesLeft() < 80 ||
            !Highlighted(4, cameraSelected ? 104 : 82))
        {
            return false;
        }

        for (var row = 0; row < 3; ++row)
        {
            for (var column = 0; column < 3; ++column)
            {
                var (labelX, labelY) = GetPropertyFieldPoint(row, column, label: true);
                var labelPixel = (labelY * Width + labelX) * 3;
                if (Pixels[labelPixel] is < 32 or > 58 || Pixels[labelPixel + 1] is < 32 or > 58)
                {
                    return false;
                }

                var (x, y) = GetPropertyFieldPoint(row, column);
                if (editing == (row, column))
                {
                    if (!Highlighted(x, y))
                    {
                        return false;
                    }
                }
                else
                {
                    var pixel = (y * Width + x) * 3;
                    if (Pixels[pixel] is < 56 or > 77 || Pixels[pixel + 1] is < 58 or > 80)
                    {
                        return false;
                    }
                }
            }
        }

        return true;
    }

    private int GetPropertiesLeft()
    {
        TryGetSplitters(out var handles);
        return handles.Right + 8;
    }

    public bool HasExpectedFrame(double triangleX = 0.1, double rotationDegrees = 0, double scaleX = 0.8,
        double cameraX = 0.2)
    {
        const int tabBarTop = 36;
        const int viewportTop = 66;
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

        int ViewportPixel(double x, double y) =>
            ((viewportTop + (int)(viewportHeight * y)) * Width + left + (int)(viewportWidth * x)) * 3;

        // Each dock pane has a caption in its selected tab with a darker strip beside it.
        foreach (var pane in new[]
        {
            (0, splitters.Left), (left, right), (right + 8, Width),
        })
        {
            var selectedTab = ((tabBarTop + 5) * Width + pane.Item1 + 4) * 3;
            var strip = ((tabBarTop + 5) * Width + pane.Item2 - 4) * 3;
            var accent = ((viewportTop - 1) * Width + pane.Item1 + 4) * 3;
            var ink = false;
            for (var y = tabBarTop + 5; y < viewportTop - 1 && !ink; ++y)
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

        var toolbar = (8 * Width + Width / 2) * 3;
        var scene = ((Height - 20) * Width + 12) * 3;
        var properties = ((Height - 20) * Width + Width - 12) * 3;
        if (Pixels[toolbar] is < 55 or > 80 ||
            Pixels[scene] is < 32 or > 58 || Pixels[properties] is < 32 or > 58)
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
        for (var y = viewportTop; y < viewportTop + 56; ++y)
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
        if (whitePixels < 60 || numericRows < 7 || topmost < viewportTop + 16 ||
            topmost > viewportTop + 30 || rightmost < right - 28 || rightmost > right - 12)
        {
            return false;
        }

        // Camera at (0.2,0.1,1), vertical FOV 90 degrees, looking down -Z.
        // Independent analytic projection checks model * view * projection and resize aspect.
        var aspect = (double)viewportWidth / viewportHeight;
        var angle = rotationDegrees * Math.PI / 180;
        (double X, double Y) Project(double x, double y)
        {
            x *= scaleX;
            y *= 0.8;
            var worldX = x * Math.Cos(angle) - y * Math.Sin(angle) + triangleX;
            var worldY = x * Math.Sin(angle) + y * Math.Cos(angle) + 0.05;
            return (0.5 + (worldX - cameraX) / (2 * aspect), 0.5 - (worldY - 0.1) / 2);
        }

        var top = Project(0, 0.65);
        var bottomRight = Project(0.65, -0.65);
        var bottomLeft = Project(-0.65, -0.65);
        for (var dominant = 0; dominant < 3; ++dominant)
        {
            var weights = new[]
            {
                0.1, 0.1, 0.1,
            };
            weights[dominant] = 0.8;
            var x = top.X * weights[0] + bottomRight.X * weights[1] + bottomLeft.X * weights[2];
            var y = top.Y * weights[0] + bottomRight.Y * weights[1] + bottomLeft.Y * weights[2];
            var index = ViewportPixel(x, y);
            for (var channel = 0; channel < 3; ++channel)
            {
                if (Math.Abs(Pixels[index + channel] - ToSrgb(weights[channel])) > 20)
                {
                    return false;
                }
            }
        }

        var center = ViewportPixel((top.X + bottomRight.X + bottomLeft.X) / 3,
            (top.Y + bottomRight.Y + bottomLeft.Y) / 3);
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
