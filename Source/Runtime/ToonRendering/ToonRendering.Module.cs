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
            "../../../Assets/BuiltIn/Shaders/TexturedToon.shader.libeasset",
            "../../../Assets/BuiltIn/Shaders/TexturedToon.shader.libeasset.meta",
            "../../../Assets/BuiltIn/Shaders/TexturedToonCloth.shader.libeasset",
            "../../../Assets/BuiltIn/Shaders/TexturedToonCloth.shader.libeasset.meta",
            "../../../Assets/BuiltIn/Shaders/TexturedToonFace.shader.libeasset",
            "../../../Assets/BuiltIn/Shaders/TexturedToonFace.shader.libeasset.meta",
            "../../../Assets/BuiltIn/Shaders/TexturedToonHair.shader.libeasset",
            "../../../Assets/BuiltIn/Shaders/TexturedToonHair.shader.libeasset.meta",
        ],
    };
}
