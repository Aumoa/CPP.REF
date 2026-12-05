using BuildTool.Rules;

namespace LibeModules;

public sealed class Assets : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.Assets",
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        Role = ModuleRole.Runtime,
        GenerateReflection = true,
        PublicDependencies = ["libe.CoreObject", "libe.Numerics", "libe.Image"],
        PrivateDependencies = ["ThirdParty.LibYaml"],
    };
}
