using BuildTool.Rules;

namespace LibeModules;

public sealed class RenderCore : ModuleRules
{
    private static bool UsesMetal(BuildContext context) => context.Platform is "MacOS" or "iOS" or "iOSSimulator";

    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.RenderCore",
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        Role = ModuleRole.Runtime,
        PublicDependencies = ["libe.Assets", "libe.Numerics", "libe.Rhi"],
        OptionalPrivateDependencies = ["libe.ToonRendering"],
        Shaders =
        [
            new("../../../Assets/Shaders/ToneMap.hlsl", "VertexMain", "vs_6_0", "FullscreenVertex"),
            new("../../../Assets/Shaders/ToneMap.hlsl", "PixelMain", "ps_6_0", "ToneMapPixel"),
            new("../../../Assets/Shaders/ToneMap.hlsl", "AutomaticPixel", "ps_6_0", "ToneMapAutomatic"),
            new("../../../Assets/Shaders/ToneMap.hlsl", "LensFlarePixel", "ps_6_0", "ToneMapLensFlare"),
            new("../../../Assets/Shaders/ToneMap.hlsl", "BloomPixel", "ps_6_0", "ToneMapBloom"),
            new("../../../Assets/Shaders/Bloom.hlsl", "PrefilterPixel", "ps_6_0", "BloomPrefilter"),
            new("../../../Assets/Shaders/Bloom.hlsl", "DownsamplePixel", "ps_6_0", "BloomDownsample"),
            new("../../../Assets/Shaders/Bloom.hlsl", "UpsamplePixel", "ps_6_0", "BloomUpsample"),
            new("../../../Assets/Shaders/LensFlare.hlsl", "VisibilityPixel", "ps_6_0", "LensFlareVisibility"),
            new("../../../Assets/Shaders/AutoExposure.hlsl", "MeterPixel", "ps_6_0", "ExposureMeter"),
            new("../../../Assets/Shaders/AutoExposure.hlsl", "AdaptPixel", "ps_6_0", "ExposureAdapt"),
            new("../../../Assets/Shaders/AutoExposure.hlsl", "StorePixel", "ps_6_0", "ExposureStore"),
            new("../../../Assets/Shaders/SmaaEdges.hlsl", "PixelMain", "ps_6_0", "SmaaEdges")
            {
                // The unoptimized Metal edge kernel faults on the validated Apple GPU.
                OptimizeInDebug = UsesMetal(context),
            },
            new("../../../Assets/Shaders/SmaaWeights.hlsl", "PixelMain", "ps_6_0", "SmaaWeights"),
            new("../../../Assets/Shaders/SmaaBlend.hlsl", "PixelMain", "ps_6_0", "SmaaBlend"),
            new("../../../Assets/Shaders/Sky.hlsl", "VertexMain", "vs_6_0", "SkyVertex"),
            new("../../../Assets/Shaders/Sky.hlsl", "PixelMain", "ps_6_0", "SkyPixel"),
            new("../../../Assets/Shaders/GroundGrid.hlsl", "VertexMain", "vs_6_0", "GroundGridVertex"),
            new("../../../Assets/Shaders/GroundGrid.hlsl", "PixelMain", "ps_6_0", "GroundGridPixel"),
            new("../../../Assets/Shaders/StaticMesh.hlsl", "VertexMain", "vs_6_0", "StaticMeshVertex"),
            new("../../../Assets/Shaders/Skinning.hlsl", "SkinVertices", "cs_6_0", "Skinning"),
            new("../../../Assets/Shaders/StaticMesh.hlsl", "PixelMain", "ps_6_0", "StaticMeshPixel"),
            new("../../../Assets/Shaders/ProjectedDecal.hlsl", "VertexMain", "vs_6_0", "ProjectedDecalVertex"),
            new("../../../Assets/Shaders/ProjectedDecal.hlsl", "PixelMain", "ps_6_0", "ProjectedDecalPixel"),
            new("../../../Assets/Shaders/StaticMesh.hlsl", "LightingVertex", "vs_6_0", "DeferredLightingVertex"),
            new("../../../Assets/Shaders/StaticMesh.hlsl", "SelectionOutlinePixel", "ps_6_0", "SelectionOutlinePixel"),
            new("../../../Assets/Shaders/StaticMesh.hlsl", "LightingPixel", "ps_6_0", "DeferredLightingPixel"),
            new("../../../Assets/Shaders/StaticMesh.hlsl", "ShadowMapVertex", "vs_6_0", "ShadowMapVertex"),
            new("../../../Assets/Shaders/StaticMesh.hlsl", "ShadowMapPixel", "ps_6_0", "ShadowMapVisibility"),
            new("../../../Assets/Shaders/StaticMesh.hlsl", "SsaoPixel", "ps_6_0", "ScreenAmbientOcclusion"),
            new("../../../Assets/Shaders/StaticMesh.hlsl", "SsrPixel", "ps_6_0", "ScreenReflection"),
            new("../../../Assets/Shaders/StaticMesh.hlsl", "RayShadowPixel", "ps_6_5", "DeferredRayShadowPixel"),
            new("../../../Assets/Shaders/StaticMesh.hlsl", "RayAmbientOcclusionPixel", "ps_6_5", "DeferredRayAmbientOcclusionPixel"),
            .. context.Platform == "Windows" ? new ShaderDefinition[]
            {
                new("../../../Assets/Shaders/DynamicMesh.hlsl", "UpdateFans", "cs_6_0", "DynamicMesh"),
                new("../../../Assets/Shaders/StaticMesh.hlsl", "RayShadowRefinementPixel", "ps_6_5", "RayShadowRefinementPixel"),
                new("../../../Assets/Shaders/StaticMesh.hlsl", "AdaptiveCompositePixel", "ps_6_0", "AdaptiveCompositePixel"),
            } : [],
            new("../../../Assets/Shaders/StaticMesh.hlsl", "RayReflectionPixel", "ps_6_5", "DeferredRayReflectionPixel"),
            new("../../../Assets/Shaders/StaticMesh.hlsl", "RaySurfacePixel", "ps_6_5", "RaySurfacePixel"),
            new("../../../Assets/Shaders/StaticMesh.hlsl", "RayTransparencyPixel", "ps_6_5", "RayTransparencyPixel"),
            new("../../../Assets/Shaders/StaticMesh.hlsl", "CopyOpaquePixel", "ps_6_0", "CopyOpaquePixel"),
            new("../../../Assets/Shaders/StaticMesh.hlsl", "TransparencyCompositePixel", "ps_6_0", "TransparencyCompositePixel"),
            new("../../../Assets/Shaders/StaticMesh.hlsl", "CompositePixel", "ps_6_0", "DeferredCompositePixel")
            {
                // Unoptimized Metal resolve can produce inconsistent visibility and reflection pixels.
                OptimizeInDebug = UsesMetal(context),
            },
            UsesMetal(context)
                ? new("../../../Assets/Shaders/StaticMesh.hlsl", "ShadowCompute", "cs_6_5", "DeferredRayDispatch")
                : new("../../../Assets/Shaders/StaticMesh.hlsl", "", "lib_6_3", "DeferredRayDispatch"),
            .. UsesMetal(context) ? new ShaderDefinition[]
            {
                new("../../../Assets/Shaders/StaticMesh.hlsl", "AmbientOcclusionCompute", "cs_6_5", "DeferredAmbientOcclusionCompute"),
                new("../../../Assets/Shaders/StaticMesh.hlsl", "ReflectionCompute", "cs_6_5", "DeferredReflectionCompute"),
                new("../../../Assets/Shaders/StaticMesh.hlsl", "TransparencyCompute", "cs_6_5", "TransparencyCompute"),
            } : [],
        ],
        PrivateDependencies = context.Platform switch
        {
            "Windows" => ["libe.D3d12Rhi", "libe.Image", "ThirdParty.Smaa"],
            "Linux" or "Android" => ["libe.VulkanRhi", "libe.Image", "ThirdParty.Smaa"],
            "MacOS" or "iOS" or "iOSSimulator" => ["libe.MetalRhi", "libe.Image", "ThirdParty.Smaa"],
            _ => throw new NotSupportedException($"Unsupported render platform: {context.Platform}"),
        },
    };
}
