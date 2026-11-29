namespace libe;

public partial class TextBlock
{
    public void SetText(string text)
    {
        ScriptText.With(text, value =>
        {
            SetTextValue(value);
            return true;
        });
    }
}
