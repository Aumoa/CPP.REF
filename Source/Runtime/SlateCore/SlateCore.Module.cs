using BuildTool.Rules;

namespace LibeModules;

public sealed class SlateCore : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.SlateCore",
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        Role = ModuleRole.Runtime,
        PrivateDefinitions = ["SLATECORE_API=LIBE_HOST_API"],
        LinkWholeArchive = context.NativeGameModule is not null,
        GenerateReflection = true,
        // Reflected GameViewport inherits Panel even when no viewport is created.
        PublicDependencies = context.TargetType == TargetType.Server
            ? ["libe.CoreObject"]
            : ["libe.CoreObject", "libe.RenderCore", "libe.Font"],
        SourceDirectories = context.TargetType == TargetType.Server ? [] : ["Private"],
        SourceFiles = context.TargetType == TargetType.Server
            ? ["Private/Panel.cpp", "Private/Widget.cpp", "Private/SlatePaintContext.cpp"]
            : [],
    };
}
