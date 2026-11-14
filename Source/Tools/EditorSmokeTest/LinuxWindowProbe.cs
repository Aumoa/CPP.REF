using System.Runtime.InteropServices;

namespace EditorSmokeTest;

internal sealed class LinuxWindowProbe : WindowProbe
{
    private const string X11 = "libX11.so.6";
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

    public override bool Find(int processId) => FindChild(XDefaultRootWindow(display), processId, 0);

    private bool FindChild(nuint parent, int processId, int depth)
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
                XGetWindowProperty(display, child, XInternAtom(display, "_NET_WM_PID", false), 0, 1,
                    false, 6, out _, out var format, out var items, out _, out var value);
                try
                {
                    if (format == 32 && items == 1 && value != 0 && Marshal.ReadIntPtr(value) == processId &&
                        XGetWindowAttributes(display, child, out var attributes) != 0 && attributes.MapState == 2)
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

                if (FindChild(child, processId, depth + 1))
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

    public override (int Width, int Height) GetSize()
    {
        if (XGetWindowAttributes(display, window, out var attributes) == 0)
        {
            throw new InvalidOperationException("XGetWindowAttributes failed.");
        }

        return (attributes.Width, attributes.Height);
    }

    public override void Resize()
    {
        XResizeWindow(display, window, 960, 600);
        XSync(display, false);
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
    [DllImport(X11)]
    private static extern int XSync(nint display, bool discard);
    [DllImport(X11)]
    private static extern int XFree(nint pointer);
}
