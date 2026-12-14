using BuildTool.Rules;

namespace LibeModules;

public sealed class ToonRendering : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.ToonRendering",
        Role = ModuleRole.Runtime,
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        PublicDependencies = ["libe.Numerics"],
        RuntimeAssets =
        [
            "BuiltIn/Shaders/TexturedToon.shader.libeasset",
            "BuiltIn/Shaders/TexturedToon.shader.libeasset.meta",
            "BuiltIn/Shaders/TexturedToonCloth.shader.libeasset",
            "BuiltIn/Shaders/TexturedToonCloth.shader.libeasset.meta",
            "BuiltIn/Shaders/TexturedToonFace.shader.libeasset",
            "BuiltIn/Shaders/TexturedToonFace.shader.libeasset.meta",
            "BuiltIn/Shaders/TexturedToonHair.shader.libeasset",
            "BuiltIn/Shaders/TexturedToonHair.shader.libeasset.meta",
        ],
    };
}
