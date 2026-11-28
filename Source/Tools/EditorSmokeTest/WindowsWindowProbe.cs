using System.Runtime.InteropServices;
using System.Text;

namespace EditorSmokeTest;

internal sealed class WindowsWindowProbe : WindowProbe
{
    private nint window;
    private Point? cursorBeforeStrafe;

    public override bool Find(int processId)
    {
        EnumWindows((candidate, _) =>
        {
            GetWindowThreadProcessId(candidate, out var owner);
            if (owner != processId || !IsWindowVisible(candidate))
            {
                return true;
            }

            window = candidate;
            return false;
        }, 0);
        return window != 0;
    }

    public override string GetTitle()
    {
        var title = new StringBuilder(GetWindowTextLength(window) + 1);
        GetWindowText(window, title, title.Capacity);
        return title.ToString();
    }

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern int GetWindowTextLength(nint window);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern int GetWindowText(nint window, StringBuilder text, int capacity);

    public override (int Width, int Height) GetSize()
    {
        if (!GetClientRect(window, out var rectangle))
        {
            throw new InvalidOperationException("GetClientRect failed.");
        }

        return (rectangle.Right - rectangle.Left, rectangle.Bottom - rectangle.Top);
    }

    public override void Resize(int width = 960, int height = 600)
    {
        if (!SetWindowPos(window, 0, 0, 0, width, height, 0x0002 | 0x0004 | 0x0010))
        {
            throw new InvalidOperationException("SetWindowPos failed.");
        }
    }

    public override bool IsSuspended() => IsIconic(window);

    public override void SetSuspended(bool suspended)
    {
        ShowWindow(window, suspended ? 6 : 9);
        if (!suspended)
        {
            SetWindowPos(window, -1, 0, 0, 0, 0, 0x0001 | 0x0002);
        }
    }

    public override WindowCapture Capture()
    {
        // Read the composited desktop, including flip-model swapchains, rather than a GDI backing bitmap.
        SetWindowPos(window, -1, 0, 0, 0, 0, 0x0001 | 0x0002);
        var size = GetSize();
        var origin = new Point();
        if (!ClientToScreen(window, ref origin))
        {
            throw new InvalidOperationException("ClientToScreen failed.");
        }

        var screen = GetDC(0);
        var memory = CreateCompatibleDC(screen);
        var bitmap = CreateCompatibleBitmap(screen, size.Width, size.Height);
        var previous = SelectObject(memory, bitmap);
        try
        {
            if (!BitBlt(memory, 0, 0, size.Width, size.Height, screen, origin.X, origin.Y, 0x40cc0020))
            {
                throw new InvalidOperationException("Capturing the presented window failed.");
            }

            SelectObject(memory, previous);
            var info = new BitmapInfo
            {
                Size = 40,
                Width = size.Width,
                Height = -size.Height,
                Planes = 1,
                Bits = 32,
            };
            var bgra = new byte[checked(size.Width * size.Height * 4)];
            if (GetDIBits(memory, bitmap, 0, (uint)size.Height, bgra, ref info, 0) != size.Height)
            {
                throw new InvalidOperationException("Reading captured pixels failed.");
            }

            var rgb = new byte[checked(size.Width * size.Height * 3)];
            for (var pixel = 0; pixel < size.Width * size.Height; pixel++)
            {
                rgb[pixel * 3] = bgra[pixel * 4 + 2];
                rgb[pixel * 3 + 1] = bgra[pixel * 4 + 1];
                rgb[pixel * 3 + 2] = bgra[pixel * 4];
            }

            return new(size.Width, size.Height, rgb);
        }
        finally
        {
            SelectObject(memory, previous);
            DeleteObject(bitmap);
            DeleteDC(memory);
            ReleaseDC(0, screen);
        }
    }

    public override void Click(int x, int y, bool rightButton = false)
    {
        PostPointer(rightButton ? 0x0204u : 0x0201u, x, y, rightButton ? 2u : 1u);
        PostPointer(rightButton ? 0x0205u : 0x0202u, x, y, 0);
    }

    public override void Look(int x, int y, int deltaY)
    {
        PostPointer(0x0204, x, y, 2);
        PostPointer(0x0200, x, y + deltaY, 2);
        PostPointer(0x0205, x, y + deltaY, 0);
    }

    public override void SetStrafeRight(int x, int y, bool down)
    {
        if (down)
        {
            // SetCapture can generate a real mouse move. Start it at the synthetic press position.
            var press = new Point
            {
                X = x,
                Y = y,
            };
            if (!GetCursorPos(out var cursor) || !ClientToScreen(window, ref press) || !SetCursorPos(press.X, press.Y))
            {
                throw new InvalidOperationException("Positioning the cursor for editor strafe failed.");
            }
            cursorBeforeStrafe = cursor;
        }
        if (!PostMessageW(window, down ? 0x0100u : 0x0101u, 'D', down ? 1 : unchecked((int)0xc0000001)))
        {
            throw new InvalidOperationException("Posting editor keyboard event failed.");
        }
        PostPointer(down ? 0x0204u : 0x0205u, x, y, down ? 2u : 0u);
        if (!down && cursorBeforeStrafe is { } previous)
        {
            cursorBeforeStrafe = null;
            SetCursorPos(previous.X, previous.Y);
        }
    }

    public override void TypeText(string text)
    {
        foreach (var codeUnit in text)
        {
            if (!PostMessageW(window, 0x0102, codeUnit, 1))
            {
                throw new InvalidOperationException("Posting editor text input failed.");
            }
        }
    }

    public void CommitImeText(string text)
    {
        // Drive the default composition message path without changing the user's input language.
        PostKeyboard(0x010d, 0, 0);
        FinishTextEdit(cancel: false);
        foreach (var codeUnit in text)
        {
            PostKeyboard(0x0286, codeUnit, 1);
        }
        PostKeyboard(0x010e, 0, 0);
    }

    public override void FinishTextEdit(bool cancel) => TapKey(cancel ? 0x1bu : 0x0du);

    public override void PressKey(EditKey key, bool shift = false)
    {
        if (shift)
        {
            PostKeyboard(0x0100, 0x10, 0x002a0001);
        }

        TapKey(key switch
        {
            EditKey.Tab => 0x09u,
            EditKey.Rename => 0x71u,
            EditKey.Delete => 0x2eu,
            _ => throw new ArgumentOutOfRangeException(nameof(key)),
        });

        if (shift)
        {
            PostKeyboard(0x0101, 0x10, unchecked((int)0xc02a0001));
        }
    }

    private void TapKey(uint key)
    {
        PostKeyboard(0x0100, key, 1);
        PostKeyboard(0x0101, key, unchecked((int)0xc0000001));
    }

    private void PostKeyboard(uint message, uint value, int flags)
    {
        if (!PostMessageW(window, message, value, flags))
        {
            throw new InvalidOperationException("Posting editor keyboard event failed.");
        }
    }

    public override void BeginPointerDrag(int x, int y, int deltaX, int deltaY = 0)
    {
        PostPointer(0x0201, x, y, 1);
        PostPointer(0x0200, x + deltaX, y + deltaY, 1);
    }

    public override void EndPointerDrag(int x, int y)
    {
        PostPointer(0x0202, x, y, 0);
    }

    private void PostPointer(uint message, int x, int y, nuint buttons)
    {
        if (!PostMessageW(window, message, buttons, (y << 16) | (x & 0xffff)))
        {
            throw new InvalidOperationException("Posting editor pointer event failed.");
        }
    }

    public override void Close()
    {
        if (!PostMessageW(window, 0x0010, 0, 0))
        {
            throw new InvalidOperationException("Posting WM_CLOSE failed.");
        }
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct Rectangle
    {
        public int Left;
        public int Top;
        public int Right;
        public int Bottom;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct Point
    {
        public int X, Y;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct BitmapInfo
    {
        public uint Size;
        public int Width, Height;
        public ushort Planes, Bits;
        public uint Compression, ImageSize;
        public int PixelsPerMeterX, PixelsPerMeterY;
        public uint ColorsUsed, ColorsImportant;
    }

    [DllImport("user32.dll")]
    private static extern bool IsIconic(nint window);
    [DllImport("user32.dll")]
    private static extern bool ShowWindow(nint window, int command);
    [DllImport("user32.dll")]
    private static extern bool ClientToScreen(nint window, ref Point point);
    [DllImport("user32.dll")]
    private static extern bool GetCursorPos(out Point point);
    [DllImport("user32.dll")]
    private static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")]
    private static extern nint GetDC(nint window);
    [DllImport("user32.dll")]
    private static extern int ReleaseDC(nint window, nint dc);
    [DllImport("gdi32.dll")]
    private static extern nint CreateCompatibleDC(nint dc);
    [DllImport("gdi32.dll")]
    private static extern nint CreateCompatibleBitmap(nint dc, int width, int height);
    [DllImport("gdi32.dll")]
    private static extern nint SelectObject(nint dc, nint value);
    [DllImport("gdi32.dll")]
    private static extern bool DeleteObject(nint value);
    [DllImport("gdi32.dll")]
    private static extern bool DeleteDC(nint dc);
    [DllImport("gdi32.dll")]
    private static extern bool BitBlt(nint target, int x, int y, int width, int height, nint source, int sourceX, int sourceY, uint operation);
    [DllImport("gdi32.dll")]
    private static extern int GetDIBits(nint dc, nint bitmap, uint start, uint lines, [Out] byte[] data, ref BitmapInfo info, uint usage);

    private delegate bool EnumWindowsCallback(nint window, nint parameter);

    [DllImport("user32.dll")]
    private static extern bool EnumWindows(EnumWindowsCallback callback, nint parameter);
    [DllImport("user32.dll")]
    private static extern uint GetWindowThreadProcessId(nint window, out uint processId);
    [DllImport("user32.dll")]
    private static extern bool IsWindowVisible(nint window);
    [DllImport("user32.dll")]
    private static extern bool GetClientRect(nint window, out Rectangle rectangle);
    [DllImport("user32.dll")]
    private static extern bool SetWindowPos(nint window, nint insertAfter, int x, int y, int width, int height, uint flags);
    [DllImport("user32.dll")]
    private static extern bool PostMessageW(nint window, uint message, nuint wParam, nint lParam);
}
