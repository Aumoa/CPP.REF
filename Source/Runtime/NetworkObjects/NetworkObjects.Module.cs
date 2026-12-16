using BuildTool.Rules;

namespace LibeModules;

public sealed class NetworkObjects : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.NetworkObjects",
        Role = ModuleRole.Runtime,
        PrivateDefinitions = ["NETWORKOBJECTS_API=LIBE_HOST_API"],
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        PublicDependencies = ["libe.CoreObject", "libe.Networking", "libe.Numerics"],
        LinkWholeArchive = context.NativeGameModule is not null ||
            (context.Platform == "Windows" && context.OutputKind == TargetOutputKind.WindowedExecutable),
    };
}
