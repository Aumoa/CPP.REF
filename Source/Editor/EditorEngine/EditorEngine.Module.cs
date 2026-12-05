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
        BindingMappings =
        [
            new()
            {
                NativeType = "libe::EditorText",
                ManagedType = "libe.EditorText",
                ProviderModule = "libe.EditorEngine",
                NativeHeader = "EditorText.h",
                BoundarySize = 16,
                NativeBoundaryType = "libe::bindings::EditorTextArgument",
                ManagedBoundaryType = "libe.EditorText",
                NativeToBoundary = "libe::bindings::EditorTextToBoundary",
                NativeFromBoundary = "libe::bindings::EditorTextFromBoundary",
                ManagedToBoundary = "libe.EditorText.ToBoundary",
                ManagedFromBoundary = "libe.EditorText.FromBoundary",
                Ownership = BindingOwnership.Value,
                Forms = BindingValueForms.ReadOnlyReference,
                InputFiles = ["Private/EditorText.h", "Scripts/EditorWindow.cs"],
            },
        ],
        ManagedReferences = ["libe.Slate", "libe.SlateCore", "libe.Engine"],
        PublicDependencies = ["libe.Slate", "libe.SlateCore", "libe.Engine"],
        PrivateDependencies = ["libe.Launch", "libe.Font", "ThirdParty.NotoSans"],
        RuntimeAssets =
        [
            "../../../Assets/BuiltIn/Shaders/SurfaceTint.hlsl",
            "../../../Assets/BuiltIn/Shaders/Lit.shader.libeasset",
            "../../../Assets/BuiltIn/Shaders/Lit.shader.libeasset.meta",
            "../../../Assets/BuiltIn/Shaders/TexturedLit.shader.libeasset",
            "../../../Assets/BuiltIn/Shaders/TexturedLit.shader.libeasset.meta",
            "../../../Assets/BuiltIn/Shaders/TexturedToon.shader.libeasset",
            "../../../Assets/BuiltIn/Shaders/TexturedToon.shader.libeasset.meta",
            "../../../Assets/BuiltIn/Shaders/TexturedToonFace.shader.libeasset",
            "../../../Assets/BuiltIn/Shaders/TexturedToonFace.shader.libeasset.meta",
            "../../../Assets/BuiltIn/Shaders/Unlit.shader.libeasset",
            "../../../Assets/BuiltIn/Shaders/Unlit.shader.libeasset.meta",
            "../../../Assets/BuiltIn/Shaders/Translucent.hlsl",
            "../../../Assets/BuiltIn/Shaders/Translucent.shader.libeasset",
            "../../../Assets/BuiltIn/Shaders/Translucent.shader.libeasset.meta",
            "../../../Assets/BuiltIn/Materials/Lit.libeasset",
            "../../../Assets/BuiltIn/Materials/Lit.libeasset.meta",
            "../../../Assets/BuiltIn/Materials/Unlit.libeasset",
            "../../../Assets/BuiltIn/Materials/Unlit.libeasset.meta",
            "../../../Assets/BuiltIn/Materials/PolishedMetal.libeasset",
            "../../../Assets/BuiltIn/Materials/PolishedMetal.libeasset.meta",
            "../../../Assets/BuiltIn/Materials/Translucent.libeasset",
            "../../../Assets/BuiltIn/Materials/Translucent.libeasset.meta",
            "../../../Assets/Meshes/Primitives/Box.libeasset",
            "../../../Assets/Meshes/Primitives/Box.libeasset.meta",
            "../../../Assets/Meshes/Primitives/Sphere.libeasset",
            "../../../Assets/Meshes/Primitives/Sphere.libeasset.meta",
            "../../../Assets/Meshes/Primitives/Plane.libeasset",
            "../../../Assets/Meshes/Primitives/Plane.libeasset.meta",
        ],
    };
}
