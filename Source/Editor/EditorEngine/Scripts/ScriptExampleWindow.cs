namespace libe;

internal sealed class ScriptExampleWindow : EditorWindow
{
    internal static void Register(EditorTabGroup group)
    {
        const string id = "libe.script-example";
        group.RegisterWindow(id, "Script", new ScriptExampleWindow());
        group.OpenWindow(id);
        group.OpenWindow("libe.outliner");
    }

    public override void OnOpen()
    {
        using var content = new VerticalBox();
        using var label = CreateLabel("C# EditorWindow");
        content.AddChild(label);
        SetContent(content);
    }

    public override void OnClose()
    {
        ClearChildren();
    }
}
