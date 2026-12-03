using System.Runtime.InteropServices;

namespace libe;

/// <summary>A pinned UTF-16 argument for a synchronous editor binding call.</summary>
[StructLayout(LayoutKind.Sequential)]
public readonly struct EditorText
{
    private readonly ulong m_address;
    private readonly ulong m_length;

    internal unsafe EditorText(char* data, int length)
    {
        m_address = (ulong)data;
        m_length = (ulong)length;
    }

    public static EditorText ToBoundary(EditorText value) => value;

    public static EditorText FromBoundary(EditorText value) => value;

    internal unsafe string CopyText() => new((char*)m_address, 0, checked((int)m_length));
}

public partial class EditorWindow
{
    public unsafe TextBlock CreateLabel(string text)
    {
        ArgumentNullException.ThrowIfNull(text);
        fixed (char* data = text)
        {
            return CreateLabel(new EditorText(data, text.Length));
        }
    }
}

public partial class EditorTabGroup
{
    public void RegisterWindow(string id, string title, EditorWindow window) =>
        RegisterWindow(id, title, window, null);

    public unsafe void RegisterWindow(string id, string title, EditorWindow window, Widget? content)
    {
        ArgumentNullException.ThrowIfNull(id);
        ArgumentNullException.ThrowIfNull(title);
        fixed (char* idData = id)
        fixed (char* titleData = title)
        {
            var windowId = new EditorText(idData, id.Length);
            var windowTitle = new EditorText(titleData, title.Length);
            if (content is null)
            {
                RegisterWindow(windowId, windowTitle, window);
            }
            else
            {
                RegisterWindowWithContent(windowId, windowTitle, window, content);
            }
        }
    }

    public unsafe bool OpenWindow(string id)
    {
        ArgumentNullException.ThrowIfNull(id);
        fixed (char* data = id)
        {
            return OpenWindow(new EditorText(data, id.Length));
        }
    }

    public unsafe bool CloseWindow(string id)
    {
        ArgumentNullException.ThrowIfNull(id);
        fixed (char* data = id)
        {
            return CloseWindow(new EditorText(data, id.Length));
        }
    }
}

public partial class EditorWorkspace
{
    public unsafe void SetProjectRoot(string path)
    {
        ArgumentNullException.ThrowIfNull(path);
        fixed (char* data = path)
        {
            SetProjectRoot(new EditorText(data, path.Length));
        }
    }

    public unsafe void SetLayoutPath(string path)
    {
        ArgumentNullException.ThrowIfNull(path);
        fixed (char* data = path)
        {
            SetLayoutPath(new EditorText(data, path.Length));
        }
    }
}
