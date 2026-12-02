using System.Runtime.InteropServices;

namespace EditorSmokeTest;

internal sealed class LinuxWindowProbe : WindowProbe
{
    private const string X11 = "libX11.so.6";
    private static readonly XErrorHandler s_findErrorHandler = HandleFindError;
    private static readonly nint s_findErrorHandlerAddress = Marshal.GetFunctionPointerForDelegate(s_findErrorHandler);
    private static nint s_previousErrorHandler;
    private readonly nint display;
    private nuint window;

    public LinuxWindowProbe()
    {
        display = XOpenDisplay(0);
        if (display == 0)
        {
            throw new InvalidOperationException("Cannot open X11 display for the GUI smoke test.");
        }
    }

    public override bool Find(int processId, string? title = null)
    {
        // A preview or floating window can disappear between XQueryTree and the property reads.
        s_previousErrorHandler = XSetErrorHandler(s_findErrorHandlerAddress);
        try
        {
            return FindChild(XDefaultRootWindow(display), processId, 0, title);
        }
        finally
        {
            XSetErrorHandler(s_previousErrorHandler);
        }
    }

    private static int HandleFindError(nint source, ref XErrorEvent error)
    {
        const byte badWindow = 3;
        return error.ErrorCode == badWindow ? 0 :
            Marshal.GetDelegateForFunctionPointer<XErrorHandler>(s_previousErrorHandler)(source, ref error);
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int XErrorHandler(nint source, ref XErrorEvent error);

    [StructLayout(LayoutKind.Sequential)]
    private struct XErrorEvent
    {
        public int Type;
        public nint Display;
        public nuint ResourceId;
        public nuint Serial;
        public byte ErrorCode;
        public byte RequestCode;
        public byte MinorCode;
    }

    [DllImport(X11)]
    private static extern nint XSetErrorHandler(nint handler);

    private bool FindChild(nuint parent, int processId, int depth, string? title)
    {
        if (depth > 4 || XQueryTree(display, parent, out _, out _, out var children, out var count) == 0)
        {
            return false;
        }

        try
        {
            for (var index = 0; index < count; ++index)
            {
                var child = (nuint)Marshal.ReadIntPtr(children, index * nint.Size);
                var status = XGetWindowProperty(display, child, XInternAtom(display, "_NET_WM_PID", false), 0, 1,
                    false, 6, out _, out var format, out var items, out _, out var value);
                try
                {
                    if (status == 0 && format == 32 && items == 1 && value != 0 && Marshal.ReadIntPtr(value) == processId &&
                        XGetWindowAttributes(display, child, out var attributes) != 0 && attributes.MapState == 2 &&
                        (title is null || ReadTitle(child) == title))
                    {
                        window = child;
                        return true;
                    }
                }
                finally
                {
                    if (value != 0)
                    {
                        XFree(value);
                    }
                }

                if (FindChild(child, processId, depth + 1, title))
                {
                    return true;
                }
            }
        }
        finally
        {
            if (children != 0)
            {
                XFree(children);
            }
        }

        return false;
    }

    public override string GetTitle() => ReadTitle(window);

    private string ReadTitle(nuint window)
    {
        var utf8 = XInternAtom(display, "UTF8_STRING", false);
        XGetWindowProperty(display, window, XInternAtom(display, "_NET_WM_NAME", false), 0, 4096,
            false, utf8, out var type, out var format, out var items, out _, out var value);
        try
        {
            return type == utf8 && format == 8 && value != 0
                ? Marshal.PtrToStringUTF8(value, checked((int)items))! : string.Empty;
        }
        finally
        {
            if (value != 0)
            {
                XFree(value);
            }
        }
    }

    public override (int X, int Y) GetScreenOrigin()
    {
        if (XTranslateCoordinates(display, window, XDefaultRootWindow(display), 0, 0, out var x, out var y, out _) == 0)
        {
            throw new InvalidOperationException("XTranslateCoordinates failed.");
        }
        return (x, y);
    }

    [DllImport(X11)]
    private static extern int XTranslateCoordinates(nint display, nuint source, nuint destination,
        int sourceX, int sourceY, out int x, out int y, out nuint child);

    public override (int Width, int Height) GetSize()
    {
        if (XGetWindowAttributes(display, window, out var attributes) == 0)
        {
            throw new InvalidOperationException("XGetWindowAttributes failed.");
        }

        return (attributes.Width, attributes.Height);
    }

    public override void Resize(int width = 960, int height = 600)
    {
        XResizeWindow(display, window, (uint)width, (uint)height);
        XSync(display, false);
    }

    public override bool IsSuspended()
    {
        return XGetWindowAttributes(display, window, out var attributes) != 0 && attributes.MapState != 2;
    }

    public override void SetSuspended(bool suspended)
    {
        if (suspended)
        {
            XUnmapWindow(display, window);
        }
        else
        {
            XMapRaised(display, window);
        }

        XSync(display, false);
    }

    public override bool SupportsMaximizing() => HasMaximizeAtoms(XDefaultRootWindow(display), "_NET_SUPPORTED");

    public override bool IsMaximized() => HasMaximizeAtoms(window, "_NET_WM_STATE");

    private bool HasMaximizeAtoms(nuint target, string property)
    {
        const int atomType = 4;
        var horizontal = XInternAtom(display, "_NET_WM_STATE_MAXIMIZED_HORZ", false);
        var vertical = XInternAtom(display, "_NET_WM_STATE_MAXIMIZED_VERT", false);
        XGetWindowProperty(display, target, XInternAtom(display, property, false), 0, 256,
            false, atomType, out var type, out var format, out var items, out _, out var value);
        try
        {
            if (type != atomType || format != 32 || value == 0)
            {
                return false;
            }
            var hasHorizontal = false;
            var hasVertical = false;
            for (var index = 0; index < (int)items; ++index)
            {
                var atom = (nuint)Marshal.ReadIntPtr(value, index * IntPtr.Size);
                hasHorizontal |= atom == horizontal;
                hasVertical |= atom == vertical;
            }
            return hasHorizontal && hasVertical;
        }
        finally
        {
            if (value != 0)
            {
                XFree(value);
            }
        }
    }

    public override void SetMaximized(bool maximized)
    {
        var message = new ClientMessage
        {
            Type = 33,
            Display = display,
            Window = window,
            MessageType = XInternAtom(display, "_NET_WM_STATE", false),
            Format = 32,
            Data0 = maximized ? 1 : 0,
            Data1 = (nint)XInternAtom(display, "_NET_WM_STATE_MAXIMIZED_HORZ", false),
            Data2 = (nint)XInternAtom(display, "_NET_WM_STATE_MAXIMIZED_VERT", false),
            Data3 = 1,
        };
        if (XSendEvent(display, XDefaultRootWindow(display), false, (1 << 19) | (1 << 20), ref message) == 0)
        {
            throw new InvalidOperationException("Sending the X11 maximize request failed.");
        }
        XSync(display, false);
    }

    public override WindowCapture Capture()
    {
        var size = GetSize();
        var image = XGetImage(display, window, 0, 0, (uint)size.Width, (uint)size.Height, nuint.MaxValue, 2);
        if (image == 0)
        {
            throw new InvalidOperationException("XGetImage failed.");
        }

        try
        {
            var header = Marshal.PtrToStructure<ImageHeader>(image);
            if (header.RedMask == 0 || header.GreenMask == 0 || header.BlueMask == 0)
            {
                throw new NotSupportedException("The pixel probe requires an RGB X11 visual.");
            }

            static byte Channel(nuint pixel, nuint mask)
            {
                var shift = System.Numerics.BitOperations.TrailingZeroCount((ulong)mask);
                return (byte)(((pixel & mask) >> shift) * 255 / (mask >> shift));
            }

            var pixels = new byte[checked(size.Width * size.Height * 3)];
            for (var y = 0; y < size.Height; y++)
            {
                for (var x = 0; x < size.Width; x++)
                {
                    var value = XGetPixel(image, x, y);
                    var index = (y * size.Width + x) * 3;
                    pixels[index] = Channel(value, header.RedMask);
                    pixels[index + 1] = Channel(value, header.GreenMask);
                    pixels[index + 2] = Channel(value, header.BlueMask);
                }
            }

            return new(size.Width, size.Height, pixels, GetMenuBarHeight());
        }
        finally
        {
            XDestroyImage(image);
        }
    }

    private int GetMenuBarHeight()
    {
        if (XQueryTree(display, window, out _, out _, out var children, out var count) == 0)
        {
            return 0;
        }

        try
        {
            for (var index = 0; index < count; ++index)
            {
                var child = (nuint)Marshal.ReadIntPtr(children, index * nint.Size);
                if (XGetWindowAttributes(display, child, out var attributes) != 0 && attributes.MapState == 2 &&
                    attributes.OverrideRedirect != 0 && attributes.X == 0 && attributes.Y == 0 && attributes.Height > 1)
                {
                    return attributes.Height;
                }
            }
            return 0;
        }
        finally
        {
            if (children != 0)
            {
                XFree(children);
            }
        }
    }

    public override void Click(int x, int y, bool rightButton = false)
    {
        var button = rightButton ? 3u : 1u;
        SendPointer(4, 1 << 2, x, y, button, 0);
        SendPointer(5, 1 << 3, x, y, button, 1u << (7 + (int)button));
        XSync(display, false);
    }

    public override void CloseTab(int x, int y)
    {
        SendPointer(4, 1 << 2, x, y, 2, 0);
        SendPointer(5, 1 << 3, x, y, 2, 1 << 9);
        XSync(display, false);
    }

    public override void TypeText(string text)
    {
        foreach (var character in text)
        {
            SendKey(character, down: true);
            SendKey(character, down: false);
        }
        XSync(display, false);
    }

    public override void FinishTextEdit(bool cancel)
    {
        var keysym = cancel ? 0xff1bu : 0xff0du;
        SendKey(keysym, down: true);
        SendKey(keysym, down: false);
        XSync(display, false);
    }

    private void SendKey(nuint keysym, bool down)
    {
        var key = new KeyEvent
        {
            Type = down ? 2 : 3,
            Display = display,
            Window = window,
            Root = XDefaultRootWindow(display),
            KeyCode = XKeysymToKeycode(display, keysym),
            SameScreen = 1,
        };
        if (key.KeyCode == 0 || XSendKeyEvent(display, window, false, down ? 1 : 2, ref key) == 0)
        {
            throw new InvalidOperationException("Sending editor keyboard event failed.");
        }
    }

    public override void BeginPointerDrag(int x, int y, int deltaX, int deltaY = 0)
    {
        SendPointer(4, 1 << 2, x, y, 1, 0);
        SendPointer(6, 1 << 6, x + deltaX, y + deltaY, 0, 1 << 8);
        XSync(display, false);
    }

    public override void MovePointerDrag(int x, int y)
    {
        SendPointer(6, 1 << 6, x, y, 0, 1 << 8);
        XSync(display, false);
    }

    public override void EndPointerDrag(int x, int y)
    {
        SendPointer(5, 1 << 3, x, y, 1, 1 << 8);
        XSync(display, false);
    }

    private void SendPointer(int type, int mask, int x, int y, uint button, uint state)
    {
        var message = new PointerEvent
        {
            Type = type,
            Display = display,
            Window = window,
            Root = XDefaultRootWindow(display),
            X = x,
            Y = y,
            State = state,
            Detail = button,
            SameScreen = 1,
        };
        if (XSendPointerEvent(display, window, false, mask, ref message) == 0)
        {
            throw new InvalidOperationException("Sending editor pointer event failed.");
        }
    }

    public override void Close()
    {
        var message = new ClientMessage
        {
            Type = 33,
            Display = display,
            Window = window,
            MessageType = XInternAtom(display, "WM_PROTOCOLS", false),
            Format = 32,
            Data0 = (nint)XInternAtom(display, "WM_DELETE_WINDOW", false),
        };
        if (XSendEvent(display, window, false, 0, ref message) == 0)
        {
            throw new InvalidOperationException("Sending WM_DELETE_WINDOW failed.");
        }

        XSync(display, false);
    }

    public override void Dispose()
    {
        XCloseDisplay(display);
    }

    // Xlib's LP64 layout; this test tool and the Linux bootstrap currently target x64.
    [StructLayout(LayoutKind.Explicit, Size = 192)]
    private struct ClientMessage
    {
        [FieldOffset(0)] public int Type;
        [FieldOffset(24)] public nint Display;
        [FieldOffset(32)] public nuint Window;
        [FieldOffset(40)] public nuint MessageType;
        [FieldOffset(48)] public int Format;
        [FieldOffset(56)] public nint Data0;
        [FieldOffset(64)] public nint Data1;
        [FieldOffset(72)] public nint Data2;
        [FieldOffset(80)] public nint Data3;
    }

    [StructLayout(LayoutKind.Explicit, Size = 192)]
    private struct KeyEvent
    {
        [FieldOffset(0)] public int Type;
        [FieldOffset(24)] public nint Display;
        [FieldOffset(32)] public nuint Window;
        [FieldOffset(40)] public nuint Root;
        [FieldOffset(84)] public uint KeyCode;
        [FieldOffset(88)] public int SameScreen;
    }

    [StructLayout(LayoutKind.Explicit, Size = 192)]
    private struct PointerEvent
    {
        [FieldOffset(0)] public int Type;
        [FieldOffset(24)] public nint Display;
        [FieldOffset(32)] public nuint Window;
        [FieldOffset(40)] public nuint Root;
        [FieldOffset(64)] public int X;
        [FieldOffset(68)] public int Y;
        [FieldOffset(80)] public uint State;
        [FieldOffset(84)] public uint Detail;
        [FieldOffset(88)] public int SameScreen;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct WindowAttributes
    {
        public int X, Y, Width, Height, BorderWidth, Depth;
        public nint Visual;
        public nuint Root;
        public int Class, BitGravity, WinGravity, BackingStore;
        public nuint BackingPlanes, BackingPixel;
        public int SaveUnder;
        public nuint Colormap;
        public int MapInstalled, MapState;
        public nint AllEventMasks, YourEventMask, DoNotPropagateMask;
        public int OverrideRedirect;
        public nint Screen;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct ImageHeader
    {
        public int Width, Height, XOffset, Format;
        public nint Data;
        public int ByteOrder, BitmapUnit, BitmapBitOrder, BitmapPad, Depth, BytesPerLine, BitsPerPixel;
        public nuint RedMask, GreenMask, BlueMask;
    }

    [DllImport(X11)]
    private static extern nint XGetImage(nint display, nuint window, int x, int y, uint width, uint height, nuint planes, int format);
    [DllImport(X11)]
    private static extern nuint XGetPixel(nint image, int x, int y);
    [DllImport(X11)]
    private static extern int XDestroyImage(nint image);
    [DllImport(X11)]
    private static extern int XUnmapWindow(nint display, nuint window);
    [DllImport(X11)]
    private static extern int XMapRaised(nint display, nuint window);

    [DllImport(X11)]
    private static extern nint XOpenDisplay(nint name);
    [DllImport(X11)]
    private static extern int XCloseDisplay(nint display);
    [DllImport(X11)]
    private static extern nuint XDefaultRootWindow(nint display);
    [DllImport(X11)]
    private static extern int XQueryTree(nint display, nuint window, out nuint root, out nuint parent, out nint children, out int count);
    [DllImport(X11)]
    private static extern int XGetWindowProperty(nint display, nuint window, nuint property, nint offset, nint length,
        bool delete, nuint type, out nuint actualType, out int format, out nuint items, out nuint bytesAfter, out nint value);
    [DllImport(X11)]
    private static extern nuint XInternAtom(nint display, string name, bool onlyIfExists);
    [DllImport(X11)]
    private static extern int XGetWindowAttributes(nint display, nuint window, out WindowAttributes attributes);
    [DllImport(X11)]
    private static extern int XResizeWindow(nint display, nuint window, uint width, uint height);
    [DllImport(X11)]
    private static extern int XSendEvent(nint display, nuint window, bool propagate, nint mask, ref ClientMessage message);
    [DllImport(X11, EntryPoint = "XSendEvent")]
    private static extern int XSendKeyEvent(nint display, nuint window, bool propagate, nint mask, ref KeyEvent message);
    [DllImport(X11, EntryPoint = "XSendEvent")]
    private static extern int XSendPointerEvent(nint display, nuint window, bool propagate, nint mask, ref PointerEvent message);
    [DllImport(X11)]
    private static extern byte XKeysymToKeycode(nint display, nuint keysym);
    [DllImport(X11)]
    private static extern int XSync(nint display, bool discard);
    [DllImport(X11)]
    private static extern int XFree(nint pointer);
}
