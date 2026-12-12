using BuildTool.Rules;

namespace LibeModules;

public sealed class Rhi : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.Rhi",
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        Role = ModuleRole.Runtime,
        // Cameras share RhiViewport, but servers have no device implementation.
        SourceDirectories = context.TargetType == TargetType.Server ? [] : ["Private"],
        PublicDependencies = ["libe.Platform"],
    };
}
