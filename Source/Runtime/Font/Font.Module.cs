using BuildTool.Rules;

namespace LibeModules;

public sealed class Font : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.Font",
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        Role = ModuleRole.Runtime,
        PrivateDefinitions = ["FONT_API=LIBE_HOST_API"],
        LinkWholeArchive = context.NativeGameModule is not null,
        PublicDependencies = ["libe.Core"],
        PrivateDependencies = ["ThirdParty.FreeType"],
    };
}
