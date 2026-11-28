using BuildTool.Rules;

namespace LibeModules;

public sealed class EditorEngine : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.EditorEngine",
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        Role = ModuleRole.Editor,
        GenerateReflection = true,
        ManagedReferences = ["libe.Slate", "libe.SlateCore"],
        PrivateDependencies = ["libe.Launch", "libe.Engine", "libe.Font", "libe.Slate", "libe.SlateCore", "ThirdParty.Abel"],
        RuntimeAssets =
        [
            "../../../Assets/Meshes/Primitives/Box.libeasset",
            "../../../Assets/Meshes/Primitives/Sphere.libeasset",
            "../../../Assets/Meshes/Primitives/Plane.libeasset",
        ],
    };
}
