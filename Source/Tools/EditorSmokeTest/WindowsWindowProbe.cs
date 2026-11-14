using System.Runtime.InteropServices;

namespace EditorSmokeTest;

internal sealed class WindowsWindowProbe : WindowProbe
{
    private nint window;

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

    public override (int Width, int Height) GetSize()
    {
        if (!GetClientRect(window, out var rectangle))
        {
            throw new InvalidOperationException("GetClientRect failed.");
        }

        return (rectangle.Right - rectangle.Left, rectangle.Bottom - rectangle.Top);
    }

    public override void Resize()
    {
        if (!SetWindowPos(window, 0, 0, 0, 960, 600, 0x0002 | 0x0004 | 0x0010))
        {
            throw new InvalidOperationException("SetWindowPos failed.");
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
