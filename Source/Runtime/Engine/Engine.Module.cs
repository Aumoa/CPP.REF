using BuildTool.Rules;

namespace LibeModules;

public sealed class Engine : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.Engine",
        Role = ModuleRole.Runtime,
        PublicDependencies = ["libe.Core", "libe.Numerics", "libe.Platform", "libe.Rhi"],
        PrivateDependencies = context.Platform switch
        {
            "Windows" => ["libe.WindowsPlatform", "libe.D3d12Rhi"],
            "Linux" => ["libe.LinuxPlatform", "libe.VulkanRhi"],
            _ => throw new NotSupportedException($"Unsupported engine platform: {context.Platform}"),
        },
    };
}
