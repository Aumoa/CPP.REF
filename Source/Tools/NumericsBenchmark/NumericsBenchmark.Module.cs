using BuildTool.Rules;

namespace LibeModules;

public sealed class NumericsBenchmark : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.NumericsBenchmark",
        Role = ModuleRole.Tool,
        GenerateBindings = false,
        PrivateDefinitions = ["NOMINMAX", "WIN32_LEAN_AND_MEAN"],
        PrivateDependencies = ["libe.Numerics"],
    };
}
