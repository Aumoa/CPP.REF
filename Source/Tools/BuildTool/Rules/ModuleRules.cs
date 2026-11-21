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
    // Explicit IDs of modules unavailable on particular platforms.
    public virtual IReadOnlyDictionary<string, string> UnsupportedPlatforms =>
        ImmutableDictionary<string, string>.Empty;

    public abstract ModuleDefinition Evaluate(BuildContext context);
}

// DXC: vs_6_0/ps_6_0 with an entry point. Metal: metal-library with an empty entry point (all functions).
public sealed record ShaderDefinition(string Source, string EntryPoint, string Profile, string Name);

public sealed record ModuleDefinition
{
    public ImmutableArray<string> SolutionDirectories
    {
        get;
        init;
    } = [];

    public ImmutableArray<string> SolutionFiles
    {
        get;
        init;
    } = [];

    public string? ThirdPartyVersion
    {
        get;
        init;
    }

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

    public ImmutableArray<string> PublicIncludePaths
    {
        get;
        init;
    } = [];

    public ImmutableArray<string> PrivateIncludePaths
    {
        get;
        init;
    } = [];

    public ImmutableArray<string> TestPaths
    {
        get;
        init;
    } = [];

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

    // Apple SDK frameworks, linked only for selected Apple targets.
    public ImmutableArray<string> Frameworks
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

// Third-party rules describe external build inputs without executing work during evaluation.
public abstract class ThirdPartyRules : ModuleRules
{
    public abstract ThirdPartyDefinition EvaluateThirdParty(BuildContext context);

    public sealed override ModuleDefinition Evaluate(BuildContext context)
    {
        var definition = EvaluateThirdParty(context)
            ?? throw new InvalidOperationException("Third-party rule returned null.");
        if (string.IsNullOrWhiteSpace(definition.Version))
        {
            throw new InvalidOperationException("Third-party version is required.");
        }

        return new ModuleDefinition
        {
            Id = definition.Id,
            ThirdPartyVersion = definition.Version,
            SolutionDirectories = definition.SolutionDirectories,
            SolutionFiles = definition.SolutionFiles,
            Role = ModuleRole.Runtime,
            SourceDirectories = definition.SourceDirectories,
            PublicIncludePaths = definition.PublicIncludePaths,
            PrivateIncludePaths = definition.PrivateIncludePaths,
            PublicDefinitions = definition.PublicDefinitions,
            PrivateDefinitions = definition.PrivateDefinitions,
            PublicDependencies = definition.PublicDependencies,
            PrivateDependencies = definition.PrivateDependencies,
            SystemLibraries = definition.SystemLibraries,
            Frameworks = definition.Frameworks,
        };
    }
}

public sealed record ThirdPartyDefinition
{
    // Paths relative to the rules directory; only affect solution browsing.
    public ImmutableArray<string> SolutionDirectories
    {
        get;
        init;
    } = [];

    public ImmutableArray<string> SolutionFiles
    {
        get;
        init;
    } = [];

    public required string Id
    {
        get;
        init;
    }

    public required string Version
    {
        get;
        init;
    }

    public ImmutableArray<string> SourceDirectories
    {
        get;
        init;
    } = [];

    public ImmutableArray<string> PublicIncludePaths
    {
        get;
        init;
    } = [];

    public ImmutableArray<string> PrivateIncludePaths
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

    public ImmutableArray<string> Frameworks
    {
        get;
        init;
    } = [];

    public ImmutableArray<string> SystemLibraries
    {
        get;
        init;
    } = [];
}
