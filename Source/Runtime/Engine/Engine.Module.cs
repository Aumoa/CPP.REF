using BuildTool.Rules;

namespace LibeModules;

public sealed class Engine : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.Engine",
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        Role = ModuleRole.Runtime,
        PrivateDefinitions = ["ENGINE_API=LIBE_HOST_API"],
        LinkWholeArchive = context.NativeGameModule is not null,
        PublicDefinitions = ["LIBE_WITH_ENGINE=1"],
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
            "Android" => ["libe.AndroidPlatform", "ThirdParty.LibYaml"],
            "iOS" or "iOSSimulator" => ["libe.IOSPlatform", "ThirdParty.LibYaml"],
            _ => throw new NotSupportedException($"Unsupported engine platform: {context.Platform}"),
        },
    };
}
