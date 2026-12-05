namespace libe;

public sealed class GameViewportProbe : Actor
{
    public override void BeginPlay()
    {
        var viewport = GameViewport ?? throw new InvalidOperationException("Missing runtime viewport.");
        var root = new Overlay();
        var button = new Overlay();
        button.AddChild(new InputBlock(root.ClearChildren));
        root.AddChild(button);
        viewport.AddWidget(root);
    }

    private sealed class InputBlock : ColorBlock
    {
        private readonly Action m_clearControls;
        private bool m_clearOnNextPress;

        public InputBlock(Action clearControls)
        {
            m_clearControls = clearControls;
            SetSize(80, 40);
            SetColor(0, 1, 0, 1);
        }

        public override bool OnPointerButton(int button, float x, float y, bool isDown)
        {
            if (isDown)
            {
                if (m_clearOnNextPress)
                {
                    m_clearControls();
                }
                else
                {
                    SetColor(1, 0, 0, 1);
                }
            }
            return true;
        }

        public override bool OnKey(int key, bool isDown)
        {
            SetColor(0, 0, 1, 1);
            m_clearOnNextPress = true;
            return true;
        }
    }
}
