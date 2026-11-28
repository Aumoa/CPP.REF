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
        PrivateDependencies = context.Platform switch
        {
            "Windows" => ["libe.D3d12Rhi", "libe.Image"],
            "Linux" => ["libe.VulkanRhi", "libe.Image"],
            "MacOS" => ["libe.MetalRhi", "libe.Image"],
            _ => throw new NotSupportedException($"Unsupported render platform: {context.Platform}"),
        },
    };
}
