namespace libe;

public sealed class GameViewportProbe : Actor
{
    public override void BeginPlay()
    {
        var viewport = GetGameViewport() ?? throw new InvalidOperationException("Missing runtime viewport.");
        viewport.AddWidget(new InputBlock());
    }

    private sealed class InputBlock : ColorBlock
    {
        public InputBlock()
        {
            SetSize(80, 40);
            SetColor(0, 1, 0, 1);
        }

        public override bool OnPointerButton(int button, float x, float y, bool isDown)
        {
            if (isDown)
            {
                SetColor(1, 0, 0, 1);
            }
            return true;
        }

        public override bool OnKey(int key, bool isDown)
        {
            SetColor(0, 0, 1, 1);
            return true;
        }
    }
}
