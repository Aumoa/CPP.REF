using BuildTool.Rules;

namespace LibeModules;

public sealed class CoreObject : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.CoreObject",
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        Role = ModuleRole.Runtime,
        PublicDependencies = ["libe.Core"],
        GenerateReflection = true,
        BindingMappings =
        [
            new()
            {
                NativeType = "libe::Colorf",
                ManagedType = "libe.Colorf",
                ProviderModule = "libe.CoreObject",
                NativeHeader = "NumericsBinding.h",
                BoundarySize = 16,
                NativeBoundaryType = "libe::bindings::NumericValue<4>",
                ManagedBoundaryType = "libe.Colorf",
                NativeToBoundary = "libe::bindings::ColorfToBoundary",
                NativeFromBoundary = "libe::bindings::ColorfFromBoundary",
                ManagedToBoundary = "libe.NumericsBinding.ToBoundary",
                ManagedFromBoundary = "libe.NumericsBinding.FromBoundary",
                Ownership = BindingOwnership.Value,
                Forms = BindingValueForms.Value | BindingValueForms.ReadOnlyReference | BindingValueForms.ReturnValue,
                InputFiles =
                [
                    "../Numerics/Public/Color.h",
                    "../Numerics/Public/NumericsBinding.h",
                    "Scripts/Numerics/Colorf.cs",
                    "Scripts/Numerics/NumericsBinding.cs",
                ],
            },
            new()
            {
                NativeType = "libe::ScriptText",
                ManagedType = "System.String",
                ProviderModule = "libe.CoreObject",
                NativeHeader = "ScriptText.h",
                NativeBoundaryType = "libe::bindings::ScriptTextArgument",
                ManagedBoundaryType = "libe.ScriptText",
                BoundarySize = 16,
                NativeToBoundary = "libe::bindings::ScriptTextToBoundary",
                NativeFromBoundary = "libe::bindings::ScriptTextFromBoundary",
                ManagedToBoundary = "libe.ScriptText.Pin",
                ManagedScopedArgument = true,
                ManagedFromBoundary = "libe.ScriptText.FromBoundary",
                Ownership = BindingOwnership.Value,
                Forms = BindingValueForms.ReadOnlyReference,
                InputFiles = ["Public/ScriptText.h", "Scripts/ScriptText.cs"],
            },
            new()
            {
                NativeType = "libe::Type",
                ManagedType = "System.Type",
                ProviderModule = "libe.CoreObject",
                NativeHeader = "NativeTypeBinding.h",
                NativeBoundaryType = "const libe::Type*",
                ManagedBoundaryType = "System.IntPtr",
                BoundarySize = 8,
                NativeToBoundary = "libe::bindings::TypeToBoundary",
                NativeFromBoundary = "libe::bindings::TypeFromBoundary",
                ManagedToBoundary = "libe.TypeBinding.ToBoundary",
                ManagedFromBoundary = "libe.TypeBinding.FromBoundary",
                Ownership = BindingOwnership.Value,
                Forms = BindingValueForms.ReadOnlyReference,
                InputFiles = ["Public/Type.h", "Public/NativeTypeBinding.h", "Scripts/TypeBinding.cs"],
            },
            new()
            {
                NativeType = "libe::Object",
                IsObject = true,
                ManagedType = "libe.Object",
                ProviderModule = "libe.CoreObject",
                NativeHeader = "Object.h",
                InputFiles = ["Public/Object.h", "Scripts/Object.cs"],
            },
            new()
            {
                NativeType = "libe::Vector2f",
                ManagedType = "libe.Vector2f",
                ProviderModule = "libe.CoreObject",
                NativeHeader = "NumericsBinding.h",
                BoundarySize = 8,
                NativeBoundaryType = "libe::bindings::NumericValue<2>",
                ManagedBoundaryType = "libe.Vector2f",
                NativeToBoundary = "libe::bindings::Vector2fToBoundary",
                NativeFromBoundary = "libe::bindings::Vector2fFromBoundary",
                ManagedToBoundary = "libe.NumericsBinding.ToBoundary",
                ManagedFromBoundary = "libe.NumericsBinding.FromBoundary",
                Ownership = BindingOwnership.Value,
                Forms = BindingValueForms.Value | BindingValueForms.ReadOnlyReference | BindingValueForms.ReturnValue,
                InputFiles =
                [
                    "../Numerics/Public/NumericsBinding.h",
                    "Scripts/Numerics/NumericsBinding.cs",
                    "../Numerics/Public/Vector.h",
                    "Scripts/Numerics/Vector2f.cs",
                ],
            },
            new()
            {
                NativeType = "libe::Vector3f",
                ManagedType = "libe.Vector3f",
                ProviderModule = "libe.CoreObject",
                NativeHeader = "NumericsBinding.h",
                BoundarySize = 12,
                NativeBoundaryType = "libe::bindings::NumericValue<3>",
                ManagedBoundaryType = "libe.Vector3f",
                NativeToBoundary = "libe::bindings::Vector3fToBoundary",
                NativeFromBoundary = "libe::bindings::Vector3fFromBoundary",
                ManagedToBoundary = "libe.NumericsBinding.ToBoundary",
                ManagedFromBoundary = "libe.NumericsBinding.FromBoundary",
                Ownership = BindingOwnership.Value,
                Forms = BindingValueForms.Value | BindingValueForms.ReadOnlyReference | BindingValueForms.ReturnValue,
                InputFiles =
                [
                    "../Numerics/Public/NumericsBinding.h",
                    "Scripts/Numerics/NumericsBinding.cs",
                    "../Numerics/Public/Vector.h",
                    "Scripts/Numerics/Vector3f.cs",
                ],
            },
            new()
            {
                NativeType = "libe::Vector4f",
                ManagedType = "libe.Vector4f",
                ProviderModule = "libe.CoreObject",
                NativeHeader = "NumericsBinding.h",
                BoundarySize = 16,
                NativeBoundaryType = "libe::bindings::NumericValue<4>",
                ManagedBoundaryType = "libe.Vector4f",
                NativeToBoundary = "libe::bindings::Vector4fToBoundary",
                NativeFromBoundary = "libe::bindings::Vector4fFromBoundary",
                ManagedToBoundary = "libe.NumericsBinding.ToBoundary",
                ManagedFromBoundary = "libe.NumericsBinding.FromBoundary",
                Ownership = BindingOwnership.Value,
                Forms = BindingValueForms.Value | BindingValueForms.ReadOnlyReference | BindingValueForms.ReturnValue,
                InputFiles =
                [
                    "../Numerics/Public/NumericsBinding.h",
                    "Scripts/Numerics/NumericsBinding.cs",
                    "../Numerics/Public/Vector.h",
                    "Scripts/Numerics/Vector4f.cs",
                ],
            },
            new()
            {
                NativeType = "libe::Quaternionf",
                ManagedType = "libe.Quaternionf",
                ProviderModule = "libe.CoreObject",
                NativeHeader = "NumericsBinding.h",
                BoundarySize = 16,
                NativeBoundaryType = "libe::bindings::NumericValue<4>",
                ManagedBoundaryType = "libe.Quaternionf",
                NativeToBoundary = "libe::bindings::QuaternionfToBoundary",
                NativeFromBoundary = "libe::bindings::QuaternionfFromBoundary",
                ManagedToBoundary = "libe.NumericsBinding.ToBoundary",
                ManagedFromBoundary = "libe.NumericsBinding.FromBoundary",
                Ownership = BindingOwnership.Value,
                Forms = BindingValueForms.Value | BindingValueForms.ReadOnlyReference | BindingValueForms.ReturnValue,
                InputFiles =
                [
                    "../Numerics/Public/NumericsBinding.h",
                    "Scripts/Numerics/NumericsBinding.cs",
                    "../Numerics/Public/Quaternion.h",
                    "Scripts/Numerics/Quaternionf.cs",
                ],
            },
            new()
            {
                NativeType = "libe::Matrix2x2f",
                ManagedType = "libe.Matrix2x2f",
                ProviderModule = "libe.CoreObject",
                NativeHeader = "NumericsBinding.h",
                BoundarySize = 16,
                NativeBoundaryType = "libe::bindings::NumericValue<4>",
                ManagedBoundaryType = "libe.Matrix2x2f",
                NativeToBoundary = "libe::bindings::Matrix2x2fToBoundary",
                NativeFromBoundary = "libe::bindings::Matrix2x2fFromBoundary",
                ManagedToBoundary = "libe.NumericsBinding.ToBoundary",
                ManagedFromBoundary = "libe.NumericsBinding.FromBoundary",
                Ownership = BindingOwnership.Value,
                Forms = BindingValueForms.Value | BindingValueForms.ReadOnlyReference | BindingValueForms.ReturnValue,
                InputFiles =
                [
                    "../Numerics/Public/NumericsBinding.h",
                    "Scripts/Numerics/NumericsBinding.cs",
                    "../Numerics/Public/Matrix.h",
                    "Scripts/Numerics/Matrix2x2f.cs",
                ],
            },
            new()
            {
                NativeType = "libe::Matrix3x2f",
                ManagedType = "libe.Matrix3x2f",
                ProviderModule = "libe.CoreObject",
                NativeHeader = "NumericsBinding.h",
                BoundarySize = 24,
                NativeBoundaryType = "libe::bindings::NumericValue<6>",
                ManagedBoundaryType = "libe.Matrix3x2f",
                NativeToBoundary = "libe::bindings::Matrix3x2fToBoundary",
                NativeFromBoundary = "libe::bindings::Matrix3x2fFromBoundary",
                ManagedToBoundary = "libe.NumericsBinding.ToBoundary",
                ManagedFromBoundary = "libe.NumericsBinding.FromBoundary",
                Ownership = BindingOwnership.Value,
                Forms = BindingValueForms.Value | BindingValueForms.ReadOnlyReference | BindingValueForms.ReturnValue,
                InputFiles =
                [
                    "../Numerics/Public/NumericsBinding.h",
                    "Scripts/Numerics/NumericsBinding.cs",
                    "../Numerics/Public/Matrix.h",
                    "Scripts/Numerics/Matrix3x2f.cs",
                ],
            },
            new()
            {
                NativeType = "libe::Matrix3x3f",
                ManagedType = "libe.Matrix3x3f",
                ProviderModule = "libe.CoreObject",
                NativeHeader = "NumericsBinding.h",
                BoundarySize = 36,
                NativeBoundaryType = "libe::bindings::NumericValue<9>",
                ManagedBoundaryType = "libe.Matrix3x3f",
                NativeToBoundary = "libe::bindings::Matrix3x3fToBoundary",
                NativeFromBoundary = "libe::bindings::Matrix3x3fFromBoundary",
                ManagedToBoundary = "libe.NumericsBinding.ToBoundary",
                ManagedFromBoundary = "libe.NumericsBinding.FromBoundary",
                Ownership = BindingOwnership.Value,
                Forms = BindingValueForms.Value | BindingValueForms.ReadOnlyReference | BindingValueForms.ReturnValue,
                InputFiles =
                [
                    "../Numerics/Public/NumericsBinding.h",
                    "Scripts/Numerics/NumericsBinding.cs",
                    "../Numerics/Public/Matrix.h",
                    "Scripts/Numerics/Matrix3x3f.cs",
                ],
            },
            new()
            {
                NativeType = "libe::Matrix4x4f",
                ManagedType = "libe.Matrix4x4f",
                ProviderModule = "libe.CoreObject",
                NativeHeader = "NumericsBinding.h",
                BoundarySize = 64,
                NativeBoundaryType = "libe::bindings::NumericValue<16>",
                ManagedBoundaryType = "libe.Matrix4x4f",
                NativeToBoundary = "libe::bindings::Matrix4x4fToBoundary",
                NativeFromBoundary = "libe::bindings::Matrix4x4fFromBoundary",
                ManagedToBoundary = "libe.NumericsBinding.ToBoundary",
                ManagedFromBoundary = "libe.NumericsBinding.FromBoundary",
                Ownership = BindingOwnership.Value,
                Forms = BindingValueForms.Value | BindingValueForms.ReadOnlyReference | BindingValueForms.ReturnValue,
                InputFiles =
                [
                    "../Numerics/Public/NumericsBinding.h",
                    "Scripts/Numerics/NumericsBinding.cs",
                    "../Numerics/Public/Matrix.h",
                    "Scripts/Numerics/Matrix4x4f.cs",
                ],
            },
            new()
            {
                NativeType = "libe::Transformf",
                ManagedType = "libe.Transformf",
                ProviderModule = "libe.CoreObject",
                NativeHeader = "NumericsBinding.h",
                BoundarySize = 40,
                NativeBoundaryType = "libe::bindings::NumericValue<10>",
                ManagedBoundaryType = "libe.Transformf",
                NativeToBoundary = "libe::bindings::TransformfToBoundary",
                NativeFromBoundary = "libe::bindings::TransformfFromBoundary",
                ManagedToBoundary = "libe.NumericsBinding.ToBoundary",
                ManagedFromBoundary = "libe.NumericsBinding.FromBoundary",
                Ownership = BindingOwnership.Value,
                Forms = BindingValueForms.Value | BindingValueForms.ReadOnlyReference | BindingValueForms.ReturnValue,
                InputFiles =
                [
                    "../Numerics/Public/NumericsBinding.h",
                    "Scripts/Numerics/NumericsBinding.cs",
                    "../Numerics/Public/Transform.h",
                    "Scripts/Numerics/Transformf.cs",
                ],
            },
            new()
            {
                NativeType = "libe::String",
                ManagedType = "System.String",
                ProviderModule = "libe.CoreObject",
                NativeHeader = "String_.h",
                InputFiles = ["../Core/Public/String_.h"],
            },
        ],
    };
}
