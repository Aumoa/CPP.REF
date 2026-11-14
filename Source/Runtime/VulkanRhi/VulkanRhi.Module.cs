using BuildTool.Rules;

namespace LibeModules;

public sealed class VulkanRhi : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.VulkanRhi",
        Role = ModuleRole.Runtime,
        PublicDependencies = ["libe.Rhi"],
        SystemLibraries = ["vulkan"],
    };
}
