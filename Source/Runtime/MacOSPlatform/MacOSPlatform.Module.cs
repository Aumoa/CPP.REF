using BuildTool.Rules;

namespace LibeModules;

public sealed class MacOSPlatform : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.MacOSPlatform",
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        Role = ModuleRole.Runtime,
        PublicDependencies = ["libe.Platform"],
        Frameworks = ["Cocoa", "CoreGraphics", "UniformTypeIdentifiers"],
    };
}
