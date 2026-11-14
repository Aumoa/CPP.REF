using BuildTool.Rules;

namespace LibeModules;

public sealed class Numerics : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.Numerics",
        Role = ModuleRole.Runtime,
        GenerateBindings = false,
    };
}
