using System.Collections.Immutable;
using System.Security.Cryptography;
using System.Text;

namespace HeaderTool;

public static partial class MetadataGenerator
{
    public static string AssemblyFunctionName(string module) => module == "libe.CoreObject"
        ? "GetCoreObjectAssembly"
        : "GetAssembly_" + Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(module)))[..32];

    public static async Task<ImmutableArray<string>> GenerateCppAsync(
        string projectRoot,
        string module,
        string moduleDirectory,
        string outputDirectory,
        CancellationToken cancellationToken = default,
        IReadOnlyList<string>? includePaths = null,
        ImmutableArray<ReflectedType> suppliedTypes = default,
        string? outputProjectRoot = null)
    {
        var includeDirectories = includePaths ?? [Path.Combine(moduleDirectory, "Public"), Path.Combine(moduleDirectory, "Private")];
        var result = await GenerateAsync(projectRoot, module, moduleDirectory, cancellationToken, includeDirectories, suppliedTypes, outputProjectRoot);
        string IncludePath(string source)
        {
            var fullPath = Path.GetFullPath(source, moduleDirectory);
            foreach (var directory in includeDirectories)
            {
                var relativePath = Path.GetRelativePath(directory, fullPath);
                if (!Path.IsPathRooted(relativePath) && relativePath != ".." &&
                    !relativePath.StartsWith(".." + Path.DirectorySeparatorChar, StringComparison.Ordinal))
                {
                    return relativePath.Replace('\\', '/');
                }
            }
            throw new InvalidOperationException($"Reflected header is outside configured include paths: {source}");
        }
        var sources = ImmutableArray.CreateBuilder<string>();
        var moduleId = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(module)))[..32];
        var isCoreObjectModule = string.Equals(module, "libe.CoreObject", StringComparison.Ordinal);
        var assemblyFunction = AssemblyFunctionName(module);
        var outputs = new HashSet<string>(OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal);
        foreach (var group in result.Metadata.Types.Where(type => type.Enum is null).GroupBy(type => type.Source, StringComparer.Ordinal))
        {
            var relative = IncludePath(group.Key);
            var stem = Path.ChangeExtension(relative, null)!.Replace('/', Path.DirectorySeparatorChar);
            var headerPath = Path.Combine(outputDirectory, stem + ".generated.h");
            var sourcePath = Path.Combine(outputDirectory, stem + ".gen.cpp");
            outputs.Add(Path.GetFullPath(headerPath));
            outputs.Add(Path.GetFullPath(sourcePath));
            if (group.Select(type => type.BodyLine).Distinct().Count() != group.Count())
            {
                throw new InvalidOperationException($"Reflected classes in {relative} must have GENERATED_BODY on separate lines.");
            }

            var id = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(module + "/" + relative)))[..16];
            var header = new StringBuilder("#pragma once\n#include \"ReflectionMacros.h\"\n#include \"Type.h\"\n");
            if (group.Any(type => type.IsValueType || !type.Fields.IsEmpty))
            {
                header.Append("#include \"Archive.h\"\n#include \"BuildConfig.h\"\n");
            }
            if (group.Any(type => !type.Fields.IsEmpty))
            {
                header.Append("namespace libe { class PropertyVisitor; }\n");
            }
            header.Append("#undef LIBE_REFLECTION_FILE_ID\n#define LIBE_REFLECTION_FILE_ID LIBE_REFLECTION_").Append(id).Append('\n');

            foreach (var type in group.Where(type => type.Functions.Any(function => function.PropertyName is not null)))
            {
                header.Append("namespace libe::bindings::generated\n{\n    struct ")
                    .Append(PropertyModel.AccessType(type.QualifiedName)).Append(";\n}\n");
            }
            foreach (var type in group)
            {
                if (type.IsValueType && !type.IsNativeOnly)
                {
                    header.Append("namespace libe::bindings::generated\n{\n    struct ")
                        .Append(StructBindingGenerator.AccessName(type.QualifiedName)).Append(";\n}\n");
                }
                var body = "LIBE_REFLECTION_" + id + "_" + type.BodyLine;
                if (!type.Fields.IsEmpty)
                {
                    header.Append("#if LIBE_EDITOR\n#define ").Append(body).Append("_PROPERTIES ")
                        .Append(type.IsValueType ? "void VisitProperties(" : "virtual void VisitProperties(")
                        .Append("::libe::PropertyVisitor& visitor)").Append(type.IsValueType ? ";\n" : " override;\n")
                        .Append("#else\n#define ").Append(body).Append("_PROPERTIES\n#endif\n");
                }
                header.Append("#define ").Append(body)
                    .Append(type.IsValueType && !type.IsNativeOnly ? " friend struct ::libe::bindings::generated::" + StructBindingGenerator.AccessName(type.QualifiedName) + "; " : " ")
                    .Append(type.Functions.Any(function => function.PropertyName is not null)
                        ? " friend struct ::libe::bindings::generated::" + PropertyModel.AccessType(type.QualifiedName) + "; " : " ")
                    .Append("public: static const ::libe::Type* StaticType() noexcept; ")
                    .Append(type.IsValueType ? "const ::libe::Type* GetType() const noexcept; " : type.BaseType is null ? "virtual const ::libe::Type* GetType() const noexcept; " :
                        "virtual const ::libe::Type* GetType() const noexcept override; ")
                    .Append(type.IsValueType ? "static const ::libe::ArchiveSchema& StaticArchiveSchema(); void Serialize(::libe::Archive& archive); " :
                        type.Fields.IsEmpty ? "" : "static const ::libe::ArchiveSchema& StaticArchiveSchema(); virtual void Serialize(::libe::Archive& archive) override; ")
                    .Append(type.Fields.IsEmpty ? "" : body + "_PROPERTIES ")
                    .Append(type.BodyAccess).Append(':').Append('\n');
            }

            var source = new StringBuilder();
            source.Append("#include \"").Append(relative).Append("\"\n#include \"SharedRef.h\"\n");
            if (group.Any(type => !type.Fields.IsEmpty))
            {
                source.Append("#if LIBE_EDITOR\n#include \"PropertyVisitor.h\"\n#endif\n");
            }
            source.Append("\nnamespace libe::reflection\n{\n    const Assembly* ").Append(assemblyFunction)
                .Append("() noexcept;\n}\n\n");
            foreach (var type in group)
            {
                var namespaceName = type.QualifiedName[..^(type.Name.Length)];
                if (namespaceName.EndsWith("::", StringComparison.Ordinal))
                {
                    namespaceName = namespaceName[..^2];
                }

                source.Append("const ::libe::Type* ").Append(type.QualifiedName).Append("::StaticType() noexcept\n{\n")
                    .Append("    static const ::libe::Type type(::libe::String(u\"").Append(namespaceName).Append("\"), ::libe::String(u\"")
                    .Append(type.Name).Append("\"), ::libe::String(u\"").Append(type.QualifiedName)
                    .Append("\"), &::libe::reflection::").Append(assemblyFunction)
                    .Append(type.BaseTypeSpelling is null ? ", nullptr" : ", &" + type.BaseTypeSpelling + "::StaticType")
                    .Append(type.IsValueType ? ", nullptr, true" :
                        ", ::libe::GetObjectInstanceFactory<::" + type.QualifiedName + ">(), false, false, &typeid(::" + type.QualifiedName + ")")
                    .Append(");\n")
                    .Append("    return &type;\n}\n\n");
                if (type.IsValueType)
                {
                    AppendStructArchive(source, type);
                }
                else if (!type.Fields.IsEmpty)
                {
                    if (type.BaseTypeSpelling is null)
                    {
                        throw new InvalidOperationException($"{type.Source}:{type.Line}: Serialized classes require an Object-derived base.");
                    }
                    source.Append("const ::libe::ArchiveSchema& ").Append(type.QualifiedName).Append("::StaticArchiveSchema()\n{\n")
                        .Append("    static const auto schema = []\n    {\n")
                        .Append("        ::libe::ArchiveSchemaBuilder builder(\"").Append(type.QualifiedName).Append("\");\n")
                        .Append("        builder.Include(").Append(type.BaseTypeSpelling).Append("::StaticArchiveSchema());\n")
                        .Append("        ::libe::ArchiveSchemaBuilder fields;\n");
                    foreach (var field in type.Fields)
                    {
                        AppendArchiveField(source, "fields", field);
                    }
                    source.Append("        builder.Field(\"").Append(type.QualifiedName).Append("\", fields.Build());\n")
                        .Append("        return builder.Build();\n    }();\n    return schema;\n}\n\n")
                        .Append("void ").Append(type.QualifiedName).Append("::Serialize(::libe::Archive& archive)\n{\n")
                        .Append("    archive.Schema(StaticArchiveSchema(), [&]\n    {\n")
                        .Append("        ").Append(type.BaseTypeSpelling).Append("::Serialize(archive);\n")
                        .Append("        archive.Record(").Append(type.BaseTypeSpelling).Append("::StaticArchiveSchema().GetFields().size(), [&]\n        {\n");
                    for (var fieldIndex = 0; fieldIndex < type.Fields.Length; ++fieldIndex)
                    {
                        source.Append("            archive.Field(").Append(fieldIndex).Append(", ").Append(type.Fields[fieldIndex].Name).Append(");\n");
                    }
                    source.Append("        });\n    });\n}\n\n");
                }
                if (!type.Fields.IsEmpty)
                {
                    source.Append("#if LIBE_EDITOR\nvoid ").Append(type.QualifiedName)
                        .Append("::VisitProperties(::libe::PropertyVisitor& visitor)\n{\n");
                    if (!type.IsValueType)
                    {
                        source.Append("    ").Append(type.BaseTypeSpelling).Append("::VisitProperties(visitor);\n");
                    }
                    foreach (var field in type.Fields)
                    {
                        source.Append("    visitor.Field(\"").Append(field.Name).Append("\", ").Append(field.Name).Append(");\n");
                    }
                    source.Append("}\n#endif\n\n");
                }
                source.Append("const ::libe::Type* ").Append(type.QualifiedName).Append("::GetType() const noexcept\n{\n")
                    .Append("    return StaticType();\n}\n\n");
            }

            await WriteIfChangedAsync(headerPath, Encoding.UTF8.GetBytes(header.ToString()), cancellationToken);
            await WriteIfChangedAsync(sourcePath, Encoding.UTF8.GetBytes(source.ToString()), cancellationToken);
            sources.Add(sourcePath);
        }

        if (isCoreObjectModule || !result.Metadata.Types.IsEmpty)
        {
            var assemblyPath = Path.Combine(outputDirectory, "Module." + moduleId + ".gen.cpp");
            if (!outputs.Add(Path.GetFullPath(assemblyPath)))
            {
                throw new InvalidOperationException($"Reflection output collision: {assemblyPath}");
            }

            var assembly = new StringBuilder("#include \"Assembly.h\"\n#include \"Type.h\"\n");
            var enums = result.Metadata.Types.Where(type => type.Enum is not null).ToArray();
            if (enums.Length != 0)
            {
                assembly.Append("#include <cstdint>\n#include <type_traits>\n");
            }
            if (isCoreObjectModule)
            {
                assembly.Append("#include \"Object.h\"\n");
            }

            foreach (var sourcePath in result.Metadata.Types.Select(type => type.Source).Distinct(StringComparer.Ordinal))
            {
                var relative = IncludePath(sourcePath);
                assembly.Append("#include \"").Append(relative).Append("\"\n");
            }

            assembly.Append("\nnamespace libe::reflection\n{\n    const Assembly* ").Append(assemblyFunction)
                .Append("() noexcept\n    {\n");
            foreach (var type in enums)
            {
                EnumBindingGenerator.AppendNativeMetadata(assembly, type, assemblyFunction);
            }
            assembly.Append("        static const Type* const types[]\n        {\n");
            if (isCoreObjectModule)
            {
                assembly.Append("            ::libe::Object::StaticType(),\n");
            }

            foreach (var type in result.Metadata.Types)
            {
                if (type.Enum is not null)
                {
                    assembly.Append("            &").Append(EnumBindingGenerator.AccessName(type.QualifiedName)).Append(",\n");
                }
                else
                {
                    assembly.Append("            ::").Append(type.QualifiedName).Append("::StaticType(),\n");
                }
            }

            assembly.Append("        };\n        static const Assembly assembly(String(u\"").Append(module)
                .Append("\"), types);\n        return &assembly;\n    }\n}\n");
            await WriteIfChangedAsync(assemblyPath, Encoding.UTF8.GetBytes(assembly.ToString()), cancellationToken);
            sources.Add(assemblyPath);
        }

        if (Directory.Exists(outputDirectory))
        {
            var enumeration = new EnumerationOptions
            {
                RecurseSubdirectories = true,
                AttributesToSkip = FileAttributes.ReparsePoint,
            };
            foreach (var path in Directory.EnumerateFiles(outputDirectory, "*", enumeration))
            {
                if ((path.EndsWith(".generated.h", StringComparison.Ordinal) ||
                    path.EndsWith(".gen.cpp", StringComparison.Ordinal)) &&
                    !outputs.Contains(Path.GetFullPath(path)))
                {
                    File.Delete(path);
                }
            }
        }

        return sources.ToImmutable();
    }

    private static void AppendArchiveField(StringBuilder source, string builder, ReflectedField field)
    {
        source.Append("        ").Append(builder).Append(".Field<decltype(").Append(field.Name).Append(")>(\"").Append(field.Name).Append('"');
        if (field.FormerlySerializedAs is { } former)
        {
            source.Append(", \"").Append(former).Append('"');
        }
        source.Append(");\n");
    }

    private static void AppendStructArchive(StringBuilder source, ReflectedType type)
    {
        source.Append("const ::libe::ArchiveSchema& ").Append(type.QualifiedName).Append("::StaticArchiveSchema()\n{\n")
            .Append("    static const auto schema = []\n    {\n")
            .Append("        ::libe::ArchiveSchemaBuilder builder(\"").Append(type.QualifiedName).Append("\");\n");
        foreach (var field in type.Fields)
        {
            AppendArchiveField(source, "builder", field);
        }
        source.Append("        return builder.Build();\n    }();\n    return schema;\n}\n\n")
            .Append("void ").Append(type.QualifiedName).Append("::Serialize(::libe::Archive& archive)\n{\n")
            .Append("    archive.Schema(StaticArchiveSchema(), [&]\n    {\n");
        for (var index = 0; index < type.Fields.Length; ++index)
        {
            source.Append("        archive.Field(").Append(index).Append(", ").Append(type.Fields[index].Name).Append(");\n");
        }
        source.Append("    });\n}\n\n");
    }
}
