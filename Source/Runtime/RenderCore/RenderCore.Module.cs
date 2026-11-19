using BuildTool.Rules;

namespace LibeModules;

public sealed class RenderCore : ModuleRules
{
    public override IReadOnlyDictionary<string, string> UnsupportedPlatforms => new Dictionary<string, string>
    {
        ["MacOS"] = "libe.RenderCore",
    };

    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.RenderCore",
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        Role = ModuleRole.Runtime,
        PublicDependencies = ["libe.Numerics", "libe.Rhi"],
        Shaders =
        [
            new("../../../Assets/Shaders/Triangle.hlsl", "VertexMain", "vs_6_0", "TriangleVertex"),
            new("../../../Assets/Shaders/Triangle.hlsl", "PixelMain", "ps_6_0", "TrianglePixel"),
        ],
        PrivateDependencies = context.Platform switch
        {
            "Windows" => ["libe.D3d12Rhi", "libe.Image"],
            "Linux" => ["libe.VulkanRhi", "libe.Image"],
            _ => throw new NotSupportedException($"Unsupported render platform: {context.Platform}"),
        },
    };
}
