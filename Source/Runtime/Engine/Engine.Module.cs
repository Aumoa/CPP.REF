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
        GenerateReflection = true,
        BindingMappings =
        [
            new()
            {
                NativeType = "libe::CameraProjection",
                ManagedType = "libe.CameraProjection",
                ProviderModule = "libe.Engine",
                NativeHeader = "CameraBinding.h",
                NativeBoundaryType = "int32_t",
                ManagedBoundaryType = "System.Int32",
                BoundarySize = 4,
                NativeToBoundary = "libe::bindings::CameraProjectionToBoundary",
                NativeFromBoundary = "libe::bindings::CameraProjectionFromBoundary",
                ManagedToBoundary = "libe.CameraProjectionBinding.ToBoundary",
                ManagedFromBoundary = "libe.CameraProjectionBinding.FromBoundary",
                Forms = BindingValueForms.Value | BindingValueForms.ReadOnlyReference | BindingValueForms.ReturnValue,
                InputFiles = ["Public/Camera.h", "Public/CameraBinding.h", "Scripts/CameraProjection.cs"],
            },
        ],
        PublicDependencies = ["libe.Assets", "libe.CoreObject", "libe.Numerics", "libe.Platform", "libe.RenderCore", "libe.SlateRhiRenderer"],
        PrivateDependencies = context.Platform switch
        {
            "Windows" => ["libe.WindowsPlatform", "ThirdParty.LibYaml"],
            "Linux" => ["libe.LinuxPlatform", "ThirdParty.LibYaml"],
            "MacOS" => ["libe.MacOSPlatform", "ThirdParty.LibYaml"],
            _ => throw new NotSupportedException($"Unsupported engine platform: {context.Platform}"),
        },
    };
}
