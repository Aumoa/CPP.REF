using System.Runtime.InteropServices;
using System.Text;

namespace EditorSmokeTest;

internal sealed class WindowsWindowProbe : WindowProbe
{
    private nint window;

    public override bool Find(int processId, string? title = null)
    {
        window = 0;
        EnumWindows((candidate, _) =>
        {
            GetWindowThreadProcessId(candidate, out var owner);
            if (owner != processId || !IsWindowVisible(candidate))
            {
                return true;
            }

            if (title is not null && ReadTitle(candidate) != title)
            {
                return true;
            }
            window = candidate;
            return false;
        }, 0);
        return window != 0;
    }

    public override string GetTitle() => ReadTitle(window);

    private static string ReadTitle(nint window)
    {
        var title = new StringBuilder(GetWindowTextLength(window) + 1);
        GetWindowText(window, title, title.Capacity);
        return title.ToString();
    }

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern int GetWindowTextLength(nint window);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern int GetWindowText(nint window, StringBuilder text, int capacity);

    public override (int X, int Y) GetScreenOrigin()
    {
        var point = new Point();
        if (!ClientToScreen(window, ref point))
        {
            throw new InvalidOperationException("ClientToScreen failed.");
        }
        return (point.X, point.Y);
    }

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

    public override bool SupportsMaximizing() => true;

    public override bool IsMaximized() => IsZoomed(window);

    public override void SetMaximized(bool maximized) => ShowWindow(window, maximized ? 3 : 9);

    public nint GetDisplay() => MonitorFromWindow(window, 2);

    public bool MoveToAnotherDisplay()
    {
        var current = GetDisplay();
        nint destination = 0;
        Rectangle bounds = default;
        EnumDisplayMonitors(0, 0, (monitor, _, rectangle, _) =>
        {
            if (monitor == current)
            {
                return true;
            }
            destination = monitor;
            bounds = Marshal.PtrToStructure<Rectangle>(rectangle);
            return false;
        }, 0);
        if (destination == 0)
        {
            return false;
        }
        if (!SetWindowPos(window, 0, bounds.Left + 48, bounds.Top + 48, 760, 520, 0x0004 | 0x0010) ||
            GetDisplay() != destination)
        {
            throw new InvalidOperationException("Could not move the editor to a second display.");
        }
        return true;
    }

    [DllImport("user32.dll")]
    private static extern bool IsZoomed(nint window);

    private delegate bool DisplayMonitorCallback(nint monitor, nint context, nint rectangle, nint parameter);

    [DllImport("user32.dll")]
    private static extern bool EnumDisplayMonitors(nint context, nint clip, DisplayMonitorCallback callback, nint parameter);

    [DllImport("user32.dll")]
    private static extern nint MonitorFromWindow(nint window, uint flags);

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

    public override void CloseTab(int x, int y)
    {
        PostPointer(0x0207, x, y, 0x0010);
        PostPointer(0x0208, x, y, 0);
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

    public override void FinishTextEdit(bool cancel) => TapKey(cancel ? 0x1bu : 0x0du);

    public void CommitImeText(string text)
    {
        // Drive the default composition message path without changing the user's input language.
        PostKeyboard(0x010d, 0, 0);
        TapKey(0x0d);
        foreach (var codeUnit in text)
        {
            PostKeyboard(0x0286, codeUnit, 1);
        }
        PostKeyboard(0x010e, 0, 0);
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
        PositionCursor(x, y);
        PostPointer(0x0201, x, y, 1);
        MovePointerDrag(x + deltaX, y + deltaY);
    }

    public override void MovePointerDrag(int x, int y)
    {
        PositionCursor(x, y);
        PostPointer(0x0200, x, y, 1);
    }

    private void PositionCursor(int x, int y)
    {
        // Win32 capture can generate a move at the real cursor position.
        var point = new Point
        {
            X = x,
            Y = y,
        };
        if (ClientToScreen(window, ref point) && MonitorFromPoint(point, 0) != 0)
        {
            SetCursorPos(point.X, point.Y);
        }
    }

    public override void EndPointerDrag(int x, int y)
    {
        PostPointer(0x0202, x, y, 0);
    }

    public void LosePointerCapture()
    {
        if (!PostMessageW(window, 0x0215, 0, 0))
        {
            throw new InvalidOperationException("Posting WM_CAPTURECHANGED failed.");
        }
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
    private static extern nint MonitorFromPoint(Point point, uint flags);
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
