using BuildTool.Rules;

namespace LibeModules;

public sealed class Assets : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.Assets",
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        Role = ModuleRole.Runtime,
        PrivateDefinitions = ["ASSETS_API=LIBE_HOST_API"],
        GenerateReflection = true,
        // Retain DLL exports from units the editor itself may never call (such as HeightField).
        LinkWholeArchive = context.NativeGameModule is not null,
        PublicDependencies = ["libe.CoreObject", "libe.Numerics", "libe.Image"],
        PrivateDependencies = ["ThirdParty.LibYaml"],
    };
}
