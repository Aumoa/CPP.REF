using System.Collections.Immutable;

namespace BuildTool.Rules;

public enum ProjectOwner
{
    Engine,
    Game
}

public enum ModuleRole
{
    Runtime,
    Editor,
    Tool
}

public enum BuildConfiguration
{
    Debug,
    Release
}

public enum TargetOutputKind
{
    StaticLibrary,
    Executable,
    WindowedExecutable
}

public sealed record BuildContext(
    string ProjectDirectory,
    string ModuleDirectory,
    string Target,
    string Platform,
    string Architecture,
    BuildConfiguration Configuration,
    TargetOutputKind OutputKind = TargetOutputKind.StaticLibrary);

// Rules return data only. No compilation or generation during evaluation.
public abstract class ModuleRules
{
    public abstract ModuleDefinition Evaluate(BuildContext context);
}

public sealed record ShaderDefinition(string Source, string EntryPoint, string Profile, string Name);

public sealed record ModuleDefinition
{
    public required string Id
    {
        get;
        init;
    }

    public required ModuleRole Role
    {
        get;
        init;
    }

    public ImmutableArray<string> SourceDirectories
    {
        get;
        init;
    } = ["Private"];

    public ImmutableArray<string> PublicIncludeDirectories
    {
        get;
        init;
    } = ["Include"];

    public ImmutableArray<string> PrivateIncludeDirectories
    {
        get;
        init;
    } = ["Private"];

    public ImmutableArray<string> PublicDependencies
    {
        get;
        init;
    } = [];

    public ImmutableArray<string> PrivateDependencies
    {
        get;
        init;
    } = [];

    public ImmutableArray<string> PublicDefinitions
    {
        get;
        init;
    } = [];

    public ImmutableArray<string> PrivateDefinitions
    {
        get;
        init;
    } = [];

    public ImmutableArray<string> SystemLibraries
    {
        get;
        init;
    } = [];

    public ImmutableArray<ShaderDefinition> Shaders
    {
        get;
        init;
    } = [];

    public bool LinkWholeArchive
    {
        get;
        init;
    }

    public bool GenerateReflection
    {
        get;
        init;
    }

    public bool GenerateBindings
    {
        get;
        init;
    }
}
