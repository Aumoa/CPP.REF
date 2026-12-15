using System.Reflection;
using System.Text.Json;

namespace libe;

public static class EditorStartup
{
    internal static EditorProject? CurrentProject
    {
        get;
        private set;
    }

    public static void Start()
    {
        CurrentProject = OpenProject(ScriptApplication.Arguments);
        if (CurrentProject is { } project)
        {
            ScriptApplication.WindowTitle = $"{project.Name} - Editor";
            var message = $"Opened game project '{project.Name}' ({project.ManifestPath}).";
            Log.Info(message, "Editor");
            Console.WriteLine(message);
        }

        using var outliner = new EditorTabGroup();
        using var viewport = new EditorTabGroup();
        using var properties = new EditorTabGroup();
        using var projectBrowser = new EditorTabGroup();

        using var outlinerAndProject = new Splitter
        {
            Horizontal = false,
            Ratio = 0.6f,
        };
        outlinerAndProject.SetMinimumSizes(160, 130);
        outlinerAndProject.AddChild(outliner);
        outlinerAndProject.AddChild(projectBrowser);

        using var viewportAndProperties = new Splitter
        {
            Ratio = 0.65f,
        };
        viewportAndProperties.SetMinimumSizes(220, 216);
        viewportAndProperties.AddChild(viewport);
        viewportAndProperties.AddChild(properties);

        using var body = new Splitter
        {
            Ratio = 0.26f,
        };
        body.SetMinimumSizes(140, 444);
        body.AddChild(outlinerAndProject);
        body.AddChild(viewportAndProperties);

        using var workspace = new EditorWorkspace();
        if (CurrentProject is { } layoutProject)
        {
            var platform = OperatingSystem.IsWindows() ? "Windows" : OperatingSystem.IsMacOS() ? "MacOS" : "Linux";
            var name = Path.GetFileNameWithoutExtension(layoutProject.ManifestPath);
            workspace.SetLayoutPath(Path.Combine(layoutProject.Root, "Artifacts", "Editor", $"{name}.{platform}.layout"));
            workspace.SetProjectRoot(layoutProject.Root);
            workspace.SetBuildService(new PlayerBuildService(layoutProject));
        }

        var metadata = typeof(EditorStartup).Assembly.GetCustomAttributes<AssemblyMetadataAttribute>().ToArray();
        var buildManifest = metadata.SingleOrDefault(attribute => attribute.Key == "libe.GameManifest")?.Value;
        var scripts = CurrentProject is { } openProject && string.Equals(openProject.ManifestPath, buildManifest,
            OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal)
            ? metadata.SingleOrDefault(attribute => attribute.Key == "libe.ManagedGameAssembly")?.Value
            : null;
        var factory = scripts is null ? new SceneActorFactory() : new ReloadableSceneActorFactory(scripts);
        workspace.SetScriptActorFactory(factory);
        var inspector = new ActorInspectorConfiguration(workspace);
        inspector.AddProperty(ActorProperties.Transform);
        ComponentInspectorStartup.Install(workspace);
        workspace.Install(body, outliner, viewport, properties, projectBrowser, CurrentProject is not null);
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

        var playerTarget = manifest.TryGetProperty("playerTarget", out var target) ? target.GetString() : null;
        return new EditorProject(name, manifestPath, playerTarget);
    }

    internal sealed record EditorProject(string Name, string ManifestPath, string? PlayerTarget)
    {
        public string Root => Path.GetDirectoryName(ManifestPath)!;
    }
}
