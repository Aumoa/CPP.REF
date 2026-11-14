using BuildTool.Rules;

namespace LibeModules;

public sealed class Rhi : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.Rhi",
        Role = ModuleRole.Runtime,
        PublicDependencies = ["libe.Platform"],
    };
}
