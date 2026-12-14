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
        SystemLibraries = context.Platform == "Windows" ? ["bcrypt.lib"] : [],
        RuntimeAssets =
        [
            "BuiltIn/Materials/Lit.libeasset",
            "BuiltIn/Materials/Lit.libeasset.meta",
            "BuiltIn/Materials/Unlit.libeasset",
            "BuiltIn/Materials/Unlit.libeasset.meta",
            "BuiltIn/Materials/PolishedMetal.libeasset",
            "BuiltIn/Materials/PolishedMetal.libeasset.meta",
            "BuiltIn/Materials/Translucent.libeasset",
            "BuiltIn/Materials/Translucent.libeasset.meta",
            "BuiltIn/Materials/Water.libeasset",
            "BuiltIn/Materials/Water.libeasset.meta",
            "Meshes/Primitives/Box.libeasset",
            "Meshes/Primitives/Box.libeasset.meta",
            "Meshes/Primitives/Sphere.libeasset",
            "Meshes/Primitives/Sphere.libeasset.meta",
            "Meshes/Primitives/Plane.libeasset",
            "Meshes/Primitives/Plane.libeasset.meta",
        ],
    };
}
