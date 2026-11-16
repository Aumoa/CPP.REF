using BuildTool.Rules;

namespace LibeModules;

public sealed class NumericsBenchmark : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.NumericsBenchmark",
        Role = ModuleRole.Tool,
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        GenerateBindings = false,
        PrivateDefinitions = ["NOMINMAX", "WIN32_LEAN_AND_MEAN"],
        PrivateDependencies = ["libe.Numerics"],
    };
}
