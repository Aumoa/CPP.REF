using BuildTool.Rules;

namespace MobileSmokeModules;

public sealed class MobileSmoke : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "MobileSmoke.Game",
        Role = ModuleRole.Runtime,
        PublicIncludePaths = [],
        PrivateIncludePaths = ["Private"],
        TestPaths = [],
        PrivateDependencies = ["libe.Core"],
        PrivateDefinitions = context.Platform == "Android" ? ["LIBE_EXPECT_ANDROID=1"] : ["LIBE_EXPECT_ANDROID=0"],
    };
}
