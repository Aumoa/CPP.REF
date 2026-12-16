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
    DebugGame,
    Development,
    Release
}

public enum TargetType
{
    Default,
    Server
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
    TargetOutputKind OutputKind = TargetOutputKind.StaticLibrary)
{
    public TargetType TargetType
    {
        get;
        init;
    }

    public BuildConfiguration TargetConfiguration
    {
        get;
        init;
    } = Configuration;

    public string? NativeGameModule
    {
        get;
        init;
    }
}

// Rules return data only. No compilation or generation during evaluation.
public abstract class ModuleRules
{
    // Explicit IDs of modules unavailable on particular platforms.
    public virtual IReadOnlyDictionary<string, string> UnsupportedPlatforms =>
        ImmutableDictionary<string, string>.Empty;

    // Authored managed source locations are configured only by Rules, then frozen after Evaluate.
    public List<string> ScriptsPath
    {
        get;
    } = ["Scripts"];

    public abstract ModuleDefinition Evaluate(BuildContext context);
}

// HLSL: vs_6_0, ps_6_0, ps_6_5 or cs_6_0 with an entry point.
// D3D12 and Vulkan accept HLSL ray pipeline libraries (lib_6_3, empty entry point).
// Metal accepts HLSL ray-query compute kernels (cs_6_5 with an entry point)
// and native MSL with the metal-library profile and an empty entry point.
public sealed record ShaderDefinition(string Source, string EntryPoint, string Profile, string Name)
{
    public bool OptimizeInDebug { get; init; }
}

public abstract record NativeDefinition
{
    public required string Id
    {
        get;
        init;
    }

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

    public ImmutableArray<string> SourceFiles
    {
        get;
        init;
    } = [];

    // Local to this compilation unit's owner; never exported to consumers.
    public ImmutableArray<string> DisabledWarnings
    {
        get;
        init;
    } = [];
}

public sealed record ModuleDefinition : NativeDefinition
{
    public ModuleDefinition()
    {
        SourceDirectories = ["Private"];
    }

    // Module-relative shared JSON input for typed native-to-script scene events.
    public string? SceneEventContract
    {
        get;
        init;
    }

    public string? ThirdPartyVersion
    {
        get;
        init;
    }

    public required ModuleRole Role
    {
        get;
        init;
    }

    // Private edges to modules already selected by the target's required graph.
    public ImmutableArray<string> OptionalPrivateDependencies
    {
        get;
        init;
    } = [];

    public ImmutableArray<string> TestPaths
    {
        get;
        init;
    } = [];

    public ImmutableArray<ShaderDefinition> Shaders
    {
        get;
        init;
    } = [];

    // Paths relative to the owning project's Assets directory, independent of the rule file.
    // Loose files are staged beneath Assets beside the executable at the same relative path.
    public ImmutableArray<string> RuntimeAssets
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

    // Frozen Rules snapshot, not a second public configuration entry point.
    internal ImmutableArray<string> ScriptsPath
    {
        get;
        init;
    } = [];

    // IDs of native owners of referenced managed assemblies (CoreObject provides managed Core).
    public ImmutableArray<string> ManagedReferences
    {
        get;
        init;
    } = [];

    public ImmutableArray<BindingTypeMapping> BindingMappings
    {
        get;
        init;
    } = [];
}

// Third-party rules describe external build inputs without executing work during evaluation.
public abstract class ThirdPartyRules : ModuleRules
{
    public abstract ThirdPartyDefinition EvaluateThirdParty(BuildContext context);

    // Extract a named self-contained source-list variable from one file, not a full CMake target.
    // Includes, definitions and feature configuration must be supplied explicitly by the caller.
    protected static ThirdPartyDefinition FromCMake(BuildContext context, string id, string version,
        string sourceVariable, IReadOnlyDictionary<string, string>? variables = null,
        string file = "CMakeLists.txt") => CMakeSourceReader.Import(context, id, version, sourceVariable, variables, file);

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
            SourceFiles = definition.SourceFiles,
            DisabledWarnings = definition.DisabledWarnings,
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

public sealed record ThirdPartyDefinition : NativeDefinition
{
    public required string Version
    {
        get;
        init;
    }
}
