using BuildTool.Rules;

namespace LibeModules;

public sealed class NetworkBenchmark : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.NetworkBenchmark",
        Role = ModuleRole.Tool,
        PublicIncludePaths = [],
        PrivateIncludePaths = ["Private"],
        TestPaths = [],
        PrivateDependencies = ["libe.Engine", "libe.NetworkObjects"],
        PrivateDefinitions = context.Platform == "Windows" ? ["NOMINMAX", "WIN32_LEAN_AND_MEAN"] : [],
    };
}
