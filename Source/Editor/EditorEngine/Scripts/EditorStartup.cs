namespace libe;

public static class EditorStartup
{
    public static void Start()
    {
        using var toolbar = CreateRegion(Region.Toolbar, 36);
        using var scene = CreateRegion(Region.Scene);
        using var viewport = CreateRegion(Region.Viewport);
        using var details = CreateRegion(Region.Details);

        using var viewportLayer = new Overlay();
        viewportLayer.AddChild(viewport);

        using var viewportAndDetails = new Splitter
        {
            Ratio = 0.75f,
        };
        viewportAndDetails.SetMinimumSizes(220, 150);
        viewportAndDetails.AddChild(viewportLayer);
        viewportAndDetails.AddChild(details);

        using var body = new Splitter
        {
            Ratio = 0.20f,
        };
        body.SetMinimumSizes(140, 378);
        body.AddChild(scene);
        body.AddChild(viewportAndDetails);

        using var root = new VerticalBox();
        root.AddChild(toolbar);
        root.AddStretchChild(body, 1);

        using var workspace = new EditorWorkspace();
        workspace.Install(root, viewport);
    }

    private static EditorRegion CreateRegion(Region kind, float height = 0)
    {
        var region = new EditorRegion();
        region.Configure((int)kind, height);
        return region;
    }

    // Matches EditorRegion's native region kinds.
    private enum Region
    {
        Toolbar,
        Scene,
        Viewport,
        Details,
    }
}
