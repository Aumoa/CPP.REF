using BuildTool.Rules;

namespace LibeModules;

public sealed class Engine : ModuleRules
{
    public override IReadOnlyDictionary<string, string> UnsupportedPlatforms { get; } = new Dictionary<string, string>
    {
        ["Android"] = "libe.Engine",
        ["iOS"] = "libe.Engine",
        ["iOSSimulator"] = "libe.Engine",
    };

    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.Engine",
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        Role = ModuleRole.Runtime,
        GenerateReflection = true,
        BindingMappings =
        [
            new()
            {
                NativeType = "libe::ScenePropertyBytes",
                ManagedType = "libe.ScenePropertyPayload",
                ProviderModule = "libe.Engine",
                NativeHeader = "ScenePropertyBytes.h",
                NativeBoundaryType = "libe::bindings::ScenePropertyBytesArgument",
                ManagedBoundaryType = "libe.ScenePropertyBytes",
                BoundarySize = 16,
                NativeToBoundary = "libe::bindings::ScenePropertyBytesToBoundary",
                NativeFromBoundary = "libe::bindings::ScenePropertyBytesFromBoundary",
                ManagedToBoundary = "libe.ScenePropertyBytes.Pin",
                ManagedScopedArgument = true,
                ManagedFromBoundary = "libe.ScenePropertyBytes.FromBoundary",
                Ownership = BindingOwnership.Value,
                Forms = BindingValueForms.ReadOnlyReference,
                InputFiles = ["Public/ScenePropertyBytes.h", "Scripts/ScenePropertyBytes.cs"],
            },
        ],
        PublicDependencies = context.TargetType == TargetType.Server
            ? ["libe.Assets", "libe.CoreObject", "libe.Numerics", "libe.Platform", "libe.Rhi", "libe.SlateCore"]
            : ["libe.Assets", "libe.CoreObject", "libe.Numerics", "libe.Platform", "libe.RenderCore", "libe.SlateRhiRenderer"],
        PrivateDependencies = context.Platform switch
        {
            "Windows" => ["libe.WindowsPlatform", "ThirdParty.LibYaml"],
            "Linux" => ["libe.LinuxPlatform", "ThirdParty.LibYaml"],
            "MacOS" => ["libe.MacOSPlatform", "ThirdParty.LibYaml"],
            _ => throw new NotSupportedException($"Unsupported engine platform: {context.Platform}"),
        },
    };
}
