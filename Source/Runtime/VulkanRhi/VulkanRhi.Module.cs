using BuildTool.Rules;

namespace LibeModules;

public sealed class VulkanRhi : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.VulkanRhi",
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        Role = ModuleRole.Runtime,
        PublicDependencies = ["libe.Rhi"],
        PrivateDefinitions = context.Platform switch
        {
            "Linux" => ["VK_USE_PLATFORM_XLIB_KHR"],
            "Android" => ["VK_USE_PLATFORM_ANDROID_KHR"],
            _ => [],
        },
        SystemLibraries = ["vulkan"],
    };
}
