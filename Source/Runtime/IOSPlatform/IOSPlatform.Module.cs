using BuildTool.Rules;

namespace LibeModules;

public sealed class IOSPlatform : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.IOSPlatform",
        PublicIncludePaths = [],
        PrivateIncludePaths = ["Private"],
        TestPaths = [],
        Role = ModuleRole.Runtime,
        PublicDependencies = ["libe.Platform"],
        Frameworks = ["UIKit"],
    };
}
