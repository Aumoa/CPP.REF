using BuildTool.Rules;

namespace LibeModules;

public sealed class SlateCore : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.SlateCore",
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        Role = ModuleRole.Runtime,
        GenerateReflection = true,
        PublicDependencies = ["libe.CoreObject", "libe.RenderCore", "libe.Font"],
    };
}
