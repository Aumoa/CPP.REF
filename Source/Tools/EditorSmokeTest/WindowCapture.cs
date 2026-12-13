using System.Buffers.Binary;
using System.IO.Compression;
using System.Text;

namespace EditorSmokeTest;

internal sealed record WindowCapture(int Width, int Height, byte[] Pixels, int MenuBarHeight = 0)
{
    public const int SplitterWidth = 4;
    public const int ToolbarHeight = 36;

    // Native menu bars use physical pixels. Measure the first selected tab below
    // the toolbar so the probe follows the editor's scale, including fractional X11 DPI.
    public int ToolbarPixels { get; init; } = ToolbarHeight;
    public int Scale(int units) => (int)Math.Round(units * (double)ToolbarPixels / ToolbarHeight);

    public int MeasureToolbarHeight()
    {
        for (var y = MenuBarHeight + ToolbarHeight / 2; y < Math.Min(Height, MenuBarHeight + ToolbarHeight * 8); ++y)
        {
            if (IsSelectedTab(3, y))
            {
                return y - MenuBarHeight;
            }
        }
        return ToolbarHeight;
    }

    private bool IsSelectedTab(int x, int y)
    {
        var offset = (y * Width + x) * 3;
        return Pixels[offset] is >= 70 and <= 76 && Pixels[offset + 1] is >= 75 and <= 81 &&
            Pixels[offset + 2] is >= 84 and <= 90;
    }

    public WindowCapture CropToolbar()
    {
        var rows = Math.Min(Height, MenuBarHeight + ToolbarPixels);
        return new WindowCapture(Width, Height - rows, Pixels.AsSpan(rows * Width * 3).ToArray())
        {
            ToolbarPixels = ToolbarPixels,
        };
    }

    public bool HasPlayToolbar(bool? isPlaying = null)
    {
        if (Height < MenuBarHeight + ToolbarPixels || Width < ToolbarPixels)
        {
            return false;
        }

        var center = Width / 2;
        var y = MenuBarHeight + ToolbarPixels / 2;
        var button = GetBrightnessAt(center - Scale(12), y);
        var icon = GetBrightnessAt(center, y);
        var corner = GetBrightnessAt(center + Scale(3), y - Scale(4));
        if (icon <= button + 90)
        {
            return false;
        }

        return isPlaying is null || (corner > button + 90) == isPlaying;
    }

    public bool TryGetSplitters(out (int Left, int Right) splitters)
    {
        splitters = default;
        var left = -1;
        var y = Height - 8;
        if (y < 36)
        {
            return false;
        }

        var handleWidth = Scale(SplitterWidth);
        // Inward rounding can trim a pixel from a scaled handle.
        var minimum = ToolbarPixels == ToolbarHeight ? handleWidth : Math.Max(1, handleWidth - 1);
        for (var x = 0; x + minimum <= Width; ++x)
        {
            var pixel = (y * Width + x) * 3;
            if (Pixels.AsSpan(pixel, minimum * 3).IndexOfAnyExceptInRange((byte)108, (byte)128) >= 0)
            {
                continue;
            }

            if (left < 0)
            {
                left = x;
                x += handleWidth - 1;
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

        var handleWidth = Scale(SplitterWidth);
        var outlinerWidth = (Width - handleWidth) * 0.26;
        var propertiesWidth = (Width - 2 * handleWidth - outlinerWidth) * 0.35;
        return Math.Abs(handles.Left - outlinerWidth) <= 1 &&
            Math.Abs(Width - handles.Right - handleWidth - propertiesWidth) <= 1;
    }

    public bool HasCameraWorkspace(bool hasCameraActor, bool sceneView = false, bool hasActiveCamera = true)
    {
        var viewportTop = Scale(30);
        if (Width < 320 || Height < 200 || !TryGetSplitters(out var splitters))
        {
            return false;
        }

        var left = splitters.Left + Scale(SplitterWidth);
        var right = splitters.Right;
        var viewportWidth = right - left;
        if (viewportWidth < 120 || splitters.Left < 60 || Width - right < 60)
        {
            return false;
        }

        // Each dock pane has a caption in its selected tab with a darker strip beside it.
        foreach (var pane in new[]
        {
            (0, splitters.Left), (left, right), (right + Scale(8), Width),
        })
        {
            var strip = (5 * Width + pane.Item2 - 4) * 3;
            var selectedX = pane.Item1 + (pane.Item1 == left && sceneView ? Scale(115) : 4);
            var selectedTab = (5 * Width + selectedX) * 3;
            var ink = false;
            for (var y = 5; y < viewportTop - 1 && !ink; ++y)
            {
                for (var x = pane.Item1 + 12; x < Math.Min(pane.Item1 + 82, pane.Item2); ++x)
                {
                    ink |= Pixels[(y * Width + x) * 3] > 128;
                }
            }

            if (!ink || Pixels[selectedTab] < Pixels[strip] + 24 || !HasActiveTabAt(selectedX))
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

        if ((GetActorNameWidth() != 0) != hasCameraActor)
        {
            return false;
        }

        if (sceneView || (hasCameraActor && hasActiveCamera))
        {
            return GetViewportBrightness(0.5, 0.18) > 280 && GetViewportBrightness(0.5, 0.82) > 160 &&
                (sceneView || !TryGetGroundOrigin(out _));
        }

        var message = false;
        for (var y = viewportTop; y < Height; ++y)
        {
            for (var x = left; x < right; ++x)
            {
                var offset = (y * Width + x) * 3;
                if (Pixels[offset] <= 8 && Pixels[offset + 1] <= 8 && Pixels[offset + 2] <= 8)
                {
                    continue;
                }
                if (y > viewportTop + Scale(40) || x > left + Scale(110))
                {
                    return false;
                }
                message |= Pixels[offset] > 128;
            }
        }
        return message;
    }

    public int GetActorNameWidth()
    {
        if (Height < Scale(82) || !TryGetSplitters(out var handles))
        {
            return 0;
        }

        var width = 0;
        for (var y = Scale(60); y < Scale(82); ++y)
        {
            for (var x = 12; x < handles.Left - 8; ++x)
            {
                if (Pixels[(y * Width + x) * 3] > 128)
                {
                    width = Math.Max(width, x - 11);
                }
            }
        }
        return width;
    }

    public bool HasActorInspector(bool isActive)
    {
        if (Height < 126 || !TryGetSplitters(out var handles))
        {
            return false;
        }

        var panelLeft = handles.Right + SplitterWidth;
        var checkboxBorder = (45 * Width + panelLeft + 12) * 3;
        if ((Pixels[checkboxBorder + 2] > 170) != isActive)
        {
            return false;
        }

        bool HasText(int left, int top, int bottom)
        {
            for (var y = top; y < bottom; ++y)
            {
                for (var x = left; x < Math.Min(left + 96, Width - 8); ++x)
                {
                    if (Pixels[(y * Width + x) * 3] > 155)
                    {
                        return true;
                    }
                }
            }
            return false;
        }

        return HasText(panelLeft + 36, 44, 64) && HasText(panelLeft + 16, 78, 98) &&
            HasText(panelLeft + 12, 107, 123);
    }

    public bool TryGetGroundOrigin(out int originX)
    {
        originX = 0;
        if (!TryGetSplitters(out var handles))
        {
            return false;
        }

        var markerPixels = 0;
        var redAxis = false;
        var blueAxis = false;
        for (var y = Height / 2; y < Height; ++y)
        {
            for (var x = handles.Left + Scale(SplitterWidth); x < handles.Right; ++x)
            {
                var offset = (y * Width + x) * 3;
                var red = Pixels[offset];
                var green = Pixels[offset + 1];
                var blue = Pixels[offset + 2];
                redAxis |= red > 200 && green < 135 && blue < 130;
                blueAxis |= blue > 200 && blue - green > 45 && red < 125;
                // Automatic exposure can darken the yellow origin when both views share the window.
                if (red > 205 && green > 160 && red > green && green - blue > 70)
                {
                    originX += x;
                    ++markerPixels;
                }
            }
        }

        if (markerPixels < 4 || !redAxis || !blueAxis)
        {
            return false;
        }

        originX /= markerPixels;
        return true;
    }

    public bool HasOutlinerMenuAt(int x, int y)
    {
        var offset = ((y + 10) * Width + x + 172) * 3;
        return Pixels[offset] is >= 80 and <= 95 && Pixels[offset + 1] is >= 85 and <= 100;
    }

    public bool HasActiveTabAt(int x, int? tabBottom = null)
    {
        var bottom = tabBottom ?? Scale(29);
        // At fractional scale Slate can clip the one-unit underline to zero pixels.
        return ToolbarPixels == ToolbarHeight ? Pixels[(bottom * Width + x) * 3 + 2] > 170 :
            IsSelectedTab(x, bottom - Scale(24));
    }

    public bool HasTabDropMarker(int left, int right)
    {
        for (var x = left; x < right; ++x)
        {
            var offset = (Scale(15) * Width + x) * 3;
            if (Pixels[offset] < 32 && Pixels[offset + 1] > 210 && Pixels[offset + 2] > 220)
            {
                return true;
            }
        }

        return false;
    }

    public int GetBrightnessAt(int x, int y)
    {
        var offset = (y * Width + x) * 3;
        return Pixels[offset] + Pixels[offset + 1] + Pixels[offset + 2];
    }

    public bool HasTabLabel(int left, int right) => HasBrightText(left, Scale(5), right, Scale(24));

    private bool HasBrightText(int left, int top, int right, int bottom)
    {
        for (var y = top; y < bottom; ++y)
        {
            for (var x = left; x < right; ++x)
            {
                if (Pixels[(y * Width + x) * 3] > 150)
                {
                    return true;
                }
            }
        }

        return false;
    }

    public bool HasOutlinerSceneHeader() => HasOutlinerText(38);

    public bool HasOutlinerActorAt(int row) => HasOutlinerText(60 + row * 22);

    private bool HasOutlinerText(int top)
    {
        for (var y = Scale(top); y < Scale(top + 22); ++y)
        {
            for (var x = 10; x < 85; ++x)
            {
                if (Pixels[(y * Width + x) * 3] > 150)
                {
                    return true;
                }
            }
        }

        return false;
    }

    public int GetNameCaretX()
    {
        return TryGetSplitters(out var handles) ? FindCaret(handles.Right + 40, 45) : 0;
    }

    private int FindCaret(int left, int top)
    {
        const int height = 15;
        if (Height < top + height)
        {
            return 0;
        }

        for (var x = left; x < Width - 8; ++x)
        {
            var y = top;
            while (y < top + height && Pixels[(y * Width + x) * 3] > 200)
            {
                ++y;
            }
            if (y == top + height)
            {
                return x;
            }
        }
        return 0;
    }

    public bool IsOutlinerRowSelected(int row)
    {
        var offset = ((70 + row * 22) * Width + 95) * 3;
        return Pixels[offset + 2] > 105 && Pixels[offset + 2] - Pixels[offset] > 55;
    }

    public bool HasStaticMeshBox() => TryGetStaticMeshPixel(out _);

    public bool TryGetTranslationHandle(int axis, out (int X, int Y) handle)
    {
        handle = default;
        if (!TryGetSplitters(out var splitters))
        {
            return false;
        }

        var (red, green, blue) = axis switch
        {
            0 => (255, 66, 77),
            1 => (97, 249, 105),
            _ => (75, 160, 255),
        };
        var best = int.MinValue;
        for (var y = 30; y < Height; ++y)
        {
            for (var x = splitters.Left + SplitterWidth; x < splitters.Right; ++x)
            {
                var pixel = (y * Width + x) * 3;
                if (Math.Abs(Pixels[pixel] - red) > 3 || Math.Abs(Pixels[pixel + 1] - green) > 3 ||
                    Math.Abs(Pixels[pixel + 2] - blue) > 3)
                {
                    continue;
                }

                var distance = axis == 0 ? x : axis == 1 ? -y : y;
                if (distance > best)
                {
                    best = distance;
                    handle = (x, y);
                }
            }
        }
        return best != int.MinValue;
    }

    public bool HasSamePositionText(WindowCapture other)
    {
        if (Width != other.Width || Height != other.Height || !TryGetSplitters(out var splitters))
        {
            return false;
        }

        var start = splitters.Right + 16;
        var length = (Width - start - 8) * 3;
        // Include both the inline and narrow-panel positions of the Position fields.
        for (var y = 104; y < 150; ++y)
        {
            var offset = (y * Width + start) * 3;
            if (!Pixels.AsSpan(offset, length).SequenceEqual(other.Pixels.AsSpan(offset, length)))
            {
                return false;
            }
        }
        return true;
    }

    public bool TryGetStaticMeshPixel(out (int X, int Y) point)
    {
        point = default;
        if (!TryGetSplitters(out var handles))
        {
            return false;
        }

        for (var y = 38; y + 8 < Height; y += 8)
        {
            for (var x = handles.Left + Scale(SplitterWidth); x + 8 < handles.Right; x += 8)
            {
                var offset = (y * Width + x) * 3;
                var red = Pixels[offset];
                var green = Pixels[offset + 1];
                var blue = Pixels[offset + 2];
                var opposite = offset + (8 * Width + 8) * 3;
                if (red >= 115 && red - green > 48 && green - blue > 31 && blue is >= 29 and <= 85 &&
                    Math.Abs(red - Pixels[opposite]) <= 2 &&
                    Math.Abs(green - Pixels[opposite + 1]) <= 2 &&
                    Math.Abs(blue - Pixels[opposite + 2]) <= 2)
                {
                    point = (x + 4, y + 4);
                    return true;
                }
            }
        }

        return false;
    }

    public int GetViewportBrightness(double x, double y)
    {
        TryGetSplitters(out var handles);
        var left = handles.Left + Scale(SplitterWidth);
        var viewportTop = Scale(30);
        var offset = ((viewportTop + (int)(y * (Height - viewportTop))) * Width + left +
            (int)(x * (handles.Right - left))) * 3;
        return Pixels[offset] + Pixels[offset + 1] + Pixels[offset + 2];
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
