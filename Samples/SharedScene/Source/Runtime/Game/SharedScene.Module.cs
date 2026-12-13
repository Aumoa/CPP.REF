using BuildTool.Rules;

namespace SharedSceneModules;

public sealed class SharedScene : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "SharedScene.Game",
        Role = ModuleRole.Runtime,
        GenerateReflection = true,
        PublicIncludePaths = [],
        PrivateIncludePaths = ["Private"],
        TestPaths = [],
        PrivateDependencies = context.Target == "SharedScene" ? ["libe.Engine", "libe.Launch"] : ["libe.Engine"],
    };
}
