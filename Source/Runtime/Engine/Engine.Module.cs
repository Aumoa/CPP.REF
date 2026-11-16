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
        PublicDependencies = ["libe.CoreObject", "libe.Numerics", "libe.Platform", "libe.Rhi"],
        Shaders =
        [
            new("../../../Assets/Shaders/Triangle.hlsl", "VertexMain", "vs_6_0", "TriangleVertex"),
            new("../../../Assets/Shaders/Triangle.hlsl", "PixelMain", "ps_6_0", "TrianglePixel"),
        ],
        PrivateDependencies = context.Platform switch
        {
            "Windows" => ["libe.WindowsPlatform", "libe.D3d12Rhi"],
            "Linux" => ["libe.LinuxPlatform", "libe.VulkanRhi"],
            _ => throw new NotSupportedException($"Unsupported engine platform: {context.Platform}"),
        },
    };
}
