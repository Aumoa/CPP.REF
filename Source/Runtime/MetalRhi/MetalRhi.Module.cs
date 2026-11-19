using BuildTool.Rules;

namespace LibeModules;

public sealed class MetalRhi : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.MetalRhi",
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        Role = ModuleRole.Runtime,
        PublicDependencies = ["libe.Rhi"],
        Frameworks = ["Metal", "Cocoa", "QuartzCore"],
    };
}
