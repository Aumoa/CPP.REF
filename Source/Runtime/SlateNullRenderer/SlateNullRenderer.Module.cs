using BuildTool.Rules;

namespace LibeModules;

public sealed class SlateNullRenderer : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.SlateNullRenderer",
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        Role = ModuleRole.Runtime,
        PublicDependencies = ["libe.SlateCore"],
    };
}
