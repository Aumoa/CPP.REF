using BuildTool.Rules;

namespace LibeModules;

public sealed class CoreObject : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.CoreObject",
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        Role = ModuleRole.Runtime,
        PublicDependencies = ["libe.Core"],
        GenerateReflection = true,
    };
}
