using BuildTool.Rules;

namespace LibeModules;

public sealed class RenderCore : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.RenderCore",
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        Role = ModuleRole.Runtime,
        PublicDependencies = ["libe.Assets", "libe.Numerics", "libe.Rhi"],
        Shaders =
        [
            new("../../../Assets/Shaders/Sky.hlsl", "VertexMain", "vs_6_0", "SkyVertex"),
            new("../../../Assets/Shaders/Sky.hlsl", "PixelMain", "ps_6_0", "SkyPixel"),
            new("../../../Assets/Shaders/GroundGrid.hlsl", "VertexMain", "vs_6_0", "GroundGridVertex"),
            new("../../../Assets/Shaders/GroundGrid.hlsl", "PixelMain", "ps_6_0", "GroundGridPixel"),
            new("../../../Assets/Shaders/StaticMesh.hlsl", "VertexMain", "vs_6_0", "StaticMeshVertex"),
            new("../../../Assets/Shaders/StaticMesh.hlsl", "PixelMain", "ps_6_0", "StaticMeshPixel"),
            new("../../../Assets/Shaders/StaticMesh.hlsl", "LightingVertex", "vs_6_0", "DeferredLightingVertex"),
            new("../../../Assets/Shaders/StaticMesh.hlsl", "LightingPixel", "ps_6_0", "DeferredLightingPixel"),
            new("../../../Assets/Shaders/StaticMesh.hlsl", "RayVisibilityPixel", "ps_6_5", "DeferredRayVisibilityPixel"),
            new("../../../Assets/Shaders/StaticMesh.hlsl", "RayLightingPixel", "ps_6_5", "DeferredRayLightingPixel"),
            new("../../../Assets/Shaders/StaticMesh.hlsl", "DispatchLightingPixel", "ps_6_0", "DeferredDispatchLightingPixel")
            {
                // Unoptimized Metal resolve can produce inconsistent visibility and reflection pixels.
                OptimizeInDebug = context.Platform == "MacOS",
            },
            context.Platform == "MacOS"
                ? new("../../../Assets/Shaders/StaticMesh.hlsl", "DeferredRayCompute", "cs_6_5", "DeferredRayDispatch")
                : new("../../../Assets/Shaders/StaticMesh.hlsl", "", "lib_6_3", "DeferredRayDispatch"),
        ],
        RuntimeAssets =
        [
            "../../../Assets/BuiltIn/Shaders/SurfaceTint.hlsl",
            "../../../Assets/BuiltIn/Shaders/Lit.shader.libeasset",
            "../../../Assets/BuiltIn/Shaders/Lit.shader.libeasset.meta",
            "../../../Assets/BuiltIn/Shaders/Unlit.shader.libeasset",
            "../../../Assets/BuiltIn/Shaders/Unlit.shader.libeasset.meta",
            "../../../Assets/BuiltIn/Materials/Lit.libeasset",
            "../../../Assets/BuiltIn/Materials/Lit.libeasset.meta",
            "../../../Assets/BuiltIn/Materials/Unlit.libeasset",
            "../../../Assets/BuiltIn/Materials/Unlit.libeasset.meta",
            "../../../Assets/BuiltIn/Materials/PolishedMetal.libeasset",
            "../../../Assets/BuiltIn/Materials/PolishedMetal.libeasset.meta",
        ],
        PrivateDependencies = context.Platform switch
        {
            "Windows" => ["libe.D3d12Rhi", "libe.Image"],
            "Linux" => ["libe.VulkanRhi", "libe.Image"],
            "MacOS" => ["libe.MetalRhi", "libe.Image"],
            _ => throw new NotSupportedException($"Unsupported render platform: {context.Platform}"),
        },
    };
}
