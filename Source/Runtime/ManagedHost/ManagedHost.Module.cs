using BuildTool.Rules;

namespace LibeModules;

public sealed class ManagedHost : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.ManagedHost",
        Role = ModuleRole.Runtime,
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        PublicDependencies = ["libe.CoreObject"],
        PrivateDependencies = ["libe.Platform", "ThirdParty.DotNetHost"],
    };
}
