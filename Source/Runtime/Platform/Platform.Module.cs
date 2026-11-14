using BuildTool.Rules;

namespace LibeModules;

public sealed class Platform : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.Platform",
        Role = ModuleRole.Runtime,
        PublicDependencies = ["libe.Core"],
    };
}
