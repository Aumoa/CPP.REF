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
        Frameworks = context.Platform is "iOS" or "iOSSimulator"
            ? ["Metal", "UIKit", "Foundation", "QuartzCore", "CoreGraphics"]
            : ["Metal", "Cocoa", "QuartzCore"],
    };
}
