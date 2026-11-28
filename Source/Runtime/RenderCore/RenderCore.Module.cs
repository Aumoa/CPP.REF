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
        PublicDependencies = ["libe.Numerics", "libe.Rhi"],
        Shaders = context.Platform == "MacOS" ?
        [
            new("../../../Assets/Shaders/Sky.metal", "", "metal-library", "SkyLibrary"),
            new("../../../Assets/Shaders/GroundGrid.metal", "", "metal-library", "GroundGridLibrary"),
        ] :
        [
            new("../../../Assets/Shaders/Sky.hlsl", "VertexMain", "vs_6_0", "SkyVertex"),
            new("../../../Assets/Shaders/Sky.hlsl", "PixelMain", "ps_6_0", "SkyPixel"),
            new("../../../Assets/Shaders/GroundGrid.hlsl", "VertexMain", "vs_6_0", "GroundGridVertex"),
            new("../../../Assets/Shaders/GroundGrid.hlsl", "PixelMain", "ps_6_0", "GroundGridPixel"),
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
