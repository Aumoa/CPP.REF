using BuildTool.Rules;

namespace LibeModules;

public sealed class Slate : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.Slate",
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        Role = ModuleRole.Runtime,
        PrivateDefinitions = ["SLATE_API=LIBE_HOST_API"],
        LinkWholeArchive = context.NativeGameModule is not null,
        GenerateReflection = true,
        PrivateDependencies = ["ThirdParty.NotoSans", "libe.Platform"],
        RuntimeAssets = ["Licenses/NotoSans.OFL.txt"],
        PublicDependencies = ["libe.SlateCore", "libe.Core"],
    };
}
