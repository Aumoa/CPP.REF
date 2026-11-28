using System.Text.Json;

namespace libe;

public static class EditorStartup
{
    internal static EditorProject? CurrentProject
    {
        get;
        private set;
    }

    public static unsafe void Start()
    {
        CurrentProject = OpenProject(ScriptApplication.Arguments);
        if (CurrentProject is { } project)
        {
            ScriptApplication.WindowTitle = $"{project.Name} - Editor";
            Console.WriteLine($"Opened game project '{project.Name}' ({project.ManifestPath}).");
        }

        using var outliner = CreateRegion(Region.Outliner);
        using var viewport = CreateRegion(Region.Viewport);
        using var properties = CreateRegion(Region.Properties);
        using var projectBrowser = CreateRegion(Region.Project);

        using var outlinerWindow = CreateDockWindow(Region.Outliner, outliner);
        using var viewportWindow = CreateDockWindow(Region.Viewport, viewport);
        using var propertiesWindow = CreateDockWindow(Region.Properties, properties);
        using var projectWindow = CreateDockWindow(Region.Project, projectBrowser);

        using var outlinerAndProject = new Splitter
        {
            Horizontal = false,
            Ratio = 0.6f,
        };
        outlinerAndProject.SetMinimumSizes(160, 130);
        outlinerAndProject.AddChild(outlinerWindow);
        outlinerAndProject.AddChild(projectWindow);

        using var viewportAndProperties = new Splitter
        {
            Ratio = 0.65f,
        };
        viewportAndProperties.SetMinimumSizes(220, 216);
        viewportAndProperties.AddChild(viewportWindow);
        viewportAndProperties.AddChild(propertiesWindow);

        using var body = new Splitter
        {
            Ratio = 0.26f,
        };
        body.SetMinimumSizes(140, 444);
        body.AddChild(outlinerAndProject);
        body.AddChild(viewportAndProperties);

        using var workspace = new EditorWorkspace();
        var inspector = new ActorInspectorConfiguration(workspace);
        inspector.AddProperty(ActorProperties.Transform);
        fixed (char* projectRoot = CurrentProject?.Root)
        {
            workspace.Install(body, outliner, viewport, properties, projectBrowser, (nint)projectRoot);
        }
    }

    private static EditorProject? OpenProject(IReadOnlyList<string> arguments)
    {
        string? manifestPath = null;
        for (var index = 0; index < arguments.Count; ++index)
        {
            if (arguments[index] != "--project")
            {
                continue;
            }
            if (manifestPath is not null || index + 1 == arguments.Count ||
                arguments[index + 1].StartsWith("--", StringComparison.Ordinal))
            {
                throw new ArgumentException("Supply one --project <game manifest> argument.");
            }
            manifestPath = Path.GetFullPath(arguments[++index]);
        }

        if (manifestPath is null)
        {
            return null;
        }

        using var file = File.OpenRead(manifestPath);
        using var definition = JsonDocument.Parse(file);
        var manifest = definition.RootElement;
        var name = manifest.GetProperty("name").GetString();
        if (manifest.GetProperty("schemaVersion").GetInt32() != 3 ||
            manifest.GetProperty("owner").GetString() != "Game" || string.IsNullOrWhiteSpace(name))
        {
            throw new InvalidDataException($"Expected a version 3 Game manifest: {manifestPath}");
        }

        return new EditorProject(name, manifestPath);
    }

    private static EditorRegion CreateRegion(Region kind)
    {
        var region = new EditorRegion();
        region.Configure((int)kind);
        return region;
    }

    private static EditorDockWindow CreateDockWindow(Region tab, Widget content)
    {
        var window = new EditorDockWindow();
        window.Configure((int)tab);
        window.AddChild(content);
        return window;
    }

    // Matches the native region and tab roles.
    private enum Region
    {
        Outliner,
        Viewport,
        Properties,
        Project,
    }

    internal sealed record EditorProject(string Name, string ManifestPath)
    {
        public string Root => Path.GetDirectoryName(ManifestPath)!;
    }
}

internal static class EditorProjectPathBinding
{
    public static nint ToBoundary(nint value)
    {
        return value;
    }

    public static nint FromBoundary(nint value)
    {
        throw new NotSupportedException("Editor project paths are input-only.");
    }
}
