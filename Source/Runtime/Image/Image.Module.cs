using BuildTool.Rules;

namespace LibeModules;

public sealed class Image : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.Image",
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        Role = ModuleRole.Runtime,
        PrivateDependencies = ["ThirdParty.stb"],
    };
}
