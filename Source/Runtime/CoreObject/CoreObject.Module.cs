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
                NativeHeader = "Vector.h",
                InputFiles = ["../Numerics/Public/Vector.h", "Scripts/Numerics/Vector2f.cs"],
            },
            new()
            {
                NativeType = "libe::Vector3f",
                ManagedType = "libe.Vector3f",
                ProviderModule = "libe.CoreObject",
                NativeHeader = "Vector.h",
                InputFiles = ["../Numerics/Public/Vector.h", "Scripts/Numerics/Vector3f.cs"],
            },
            new()
            {
                NativeType = "libe::Vector4f",
                ManagedType = "libe.Vector4f",
                ProviderModule = "libe.CoreObject",
                NativeHeader = "Vector.h",
                InputFiles = ["../Numerics/Public/Vector.h", "Scripts/Numerics/Vector4f.cs"],
            },
            new()
            {
                NativeType = "libe::Quaternionf",
                ManagedType = "libe.Quaternionf",
                ProviderModule = "libe.CoreObject",
                NativeHeader = "Quaternion.h",
                InputFiles = ["../Numerics/Public/Quaternion.h", "Scripts/Numerics/Quaternionf.cs"],
            },
            new()
            {
                NativeType = "libe::Matrix2x2f",
                ManagedType = "libe.Matrix2x2f",
                ProviderModule = "libe.CoreObject",
                NativeHeader = "Matrix.h",
                InputFiles = ["../Numerics/Public/Matrix.h", "Scripts/Numerics/Matrix2x2f.cs"],
            },
            new()
            {
                NativeType = "libe::Matrix3x2f",
                ManagedType = "libe.Matrix3x2f",
                ProviderModule = "libe.CoreObject",
                NativeHeader = "Matrix.h",
                InputFiles = ["../Numerics/Public/Matrix.h", "Scripts/Numerics/Matrix3x2f.cs"],
            },
            new()
            {
                NativeType = "libe::Matrix3x3f",
                ManagedType = "libe.Matrix3x3f",
                ProviderModule = "libe.CoreObject",
                NativeHeader = "Matrix.h",
                InputFiles = ["../Numerics/Public/Matrix.h", "Scripts/Numerics/Matrix3x3f.cs"],
            },
            new()
            {
                NativeType = "libe::Matrix4x4f",
                ManagedType = "libe.Matrix4x4f",
                ProviderModule = "libe.CoreObject",
                NativeHeader = "Matrix.h",
                InputFiles = ["../Numerics/Public/Matrix.h", "Scripts/Numerics/Matrix4x4f.cs"],
            },
            new()
            {
                NativeType = "libe::Transformf",
                ManagedType = "libe.Transformf",
                ProviderModule = "libe.CoreObject",
                NativeHeader = "Transform.h",
                InputFiles = ["../Numerics/Public/Transform.h", "Scripts/Numerics/Transformf.cs"],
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
