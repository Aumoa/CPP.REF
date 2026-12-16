using BuildTool.Rules;

namespace LibeModules;

public sealed class Core : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.Core",
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        Role = ModuleRole.Runtime,
        PrivateDefinitions = ["CORE_API=LIBE_HOST_API"],
        LinkWholeArchive = context.NativeGameModule is not null,
        PublicDependencies = ["ThirdParty.fmt"],
    };
}
