using BuildTool.Rules;

namespace LibeModules;

public sealed class NetworkObjects : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.NetworkObjects",
        Role = ModuleRole.Runtime,
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        PublicDependencies = ["libe.CoreObject", "libe.Networking", "libe.Numerics"],
        LinkWholeArchive = context.Platform == "Windows" && context.OutputKind == TargetOutputKind.WindowedExecutable,
    };
}
