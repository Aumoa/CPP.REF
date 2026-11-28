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
        BindingMappings =
        [
            new()
            {
                NativeType = "libe::EditorProjectPath",
                ManagedType = "System.IntPtr",
                ProviderModule = "libe.EditorEngine",
                NativeHeader = "EditorProjectPath.h",
                NativeBoundaryType = "const char16_t*",
                ManagedBoundaryType = "System.IntPtr",
                BoundarySize = 8,
                NativeFromBoundary = "libe::bindings::ProjectPathFromBoundary",
                NativeToBoundary = "libe::bindings::ProjectPathToBoundary",
                ManagedFromBoundary = "libe.EditorProjectPathBinding.FromBoundary",
                ManagedToBoundary = "libe.EditorProjectPathBinding.ToBoundary",
                Ownership = BindingOwnership.Value,
                Forms = BindingValueForms.ReadOnlyReference,
            },
        ],
        RuntimeAssets =
        [
            "../../../Assets/Meshes/Primitives/Box.libeasset",
            "../../../Assets/Meshes/Primitives/Box.libeasset.meta",
            "../../../Assets/Meshes/Primitives/Sphere.libeasset",
            "../../../Assets/Meshes/Primitives/Sphere.libeasset.meta",
            "../../../Assets/Meshes/Primitives/Plane.libeasset",
            "../../../Assets/Meshes/Primitives/Plane.libeasset.meta",
        ],
    };
}
