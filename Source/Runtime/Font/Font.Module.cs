using BuildTool.Rules;

namespace LibeModules;

public sealed class Font : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.Font",
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        Role = ModuleRole.Runtime,
        PublicDependencies = ["libe.Core"],
        PrivateDependencies = ["ThirdParty.FreeType"],
    };
}
