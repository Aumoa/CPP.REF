using System.Globalization;
using libe;
using System.Text.RegularExpressions;
using BuildTool.ProjectModel;
using HeaderTool;

namespace BuildTool.Execution;

// Input order is authored field declaration order, never dictionary/file enumeration order.
internal sealed class ArchiveSchemaCatalog(IEnumerable<ReflectedType> types,
    IReadOnlyDictionary<string, string>? typeModules = null)
{
    private readonly Dictionary<string, ReflectedType> m_types = types.ToDictionary(type => type.QualifiedName, StringComparer.Ordinal);
    private readonly Dictionary<string, ArchiveLayout> m_cache = new(StringComparer.Ordinal);
    private readonly HashSet<string> m_active = new(StringComparer.Ordinal);

    public static ArchiveSchemaCatalog ForTarget(IEnumerable<EvaluatedModule> modules)
    {
        var entries = modules.SelectMany(module => module.ReflectedTypes.Select(type => (Type: type, Module: module.Id))).ToArray();
        return new(entries.Select(entry => entry.Type),
            entries.ToDictionary(entry => entry.Type.QualifiedName, entry => entry.Module, StringComparer.Ordinal));
    }

    public ArchiveLayout ResolveSceneComponent(string module, string name, string scenePath) =>
        ResolveSceneObject(module, name, scenePath, "Component");

    public ArchiveLayout ResolveSceneActor(string module, string name, string scenePath) =>
        ResolveSceneObject(module, name, scenePath, "Actor");

    private ArchiveLayout ResolveSceneObject(string module, string name, string scenePath, string kind)
    {
        if (typeModules?.GetValueOrDefault(name) != module || !m_types.TryGetValue(name, out var type) ||
            type.IsValueType || type.Enum is not null)
        {
            throw new InvalidDataException($"Scene '{scenePath}' references {kind} '{name}' from module '{module}', which is absent from the player target.");
        }

        var visited = new HashSet<string>(StringComparer.Ordinal);
        for (var ancestor = type.BaseType; ancestor is not null && visited.Add(ancestor);
             ancestor = m_types.GetValueOrDefault(ancestor)?.BaseType)
        {
            if (ancestor is "libe::StaticMeshComponent" or "libe::SkeletalMeshComponent")
            {
                break;
            }
            if (ancestor == "libe::" + kind && name is not ("libe::StaticMeshComponent" or "libe::SkeletalMeshComponent"))
            {
                return Resolve(name);
            }
        }

        throw new InvalidDataException($"Scene '{scenePath}' cannot restore '{name}' from module '{module}' as a reflected {kind}.");
    }

    public ArchiveLayout Resolve(string spelling)
    {
        var name = spelling.Replace(" ", "").TrimStart(':');
        if (m_cache.TryGetValue(name, out var existing))
        {
            return existing;
        }
        if (!m_active.Add(name))
        {
            throw new InvalidDataException($"Recursive by-value serialization schema: {name}");
        }
        try
        {
            var result = ResolveCore(name);
            m_cache.Add(name, result);
            return result;
        }
        finally
        {
            m_active.Remove(name);
        }
    }

    private ArchiveLayout ResolveCore(string name)
    {
        var shortName = name.StartsWith("libe::", StringComparison.Ordinal) ? name[6..] : name;
        shortName = shortName.StartsWith("std::", StringComparison.Ordinal) ? shortName[5..] : shortName;
        var primitive = shortName switch
        {
            "String" => ArchiveLayout.Scalar(4, 0),
            "bool" => ArchiveLayout.Scalar(3, 1),
            "float" => ArchiveLayout.Scalar(2, 4),
            "double" => ArchiveLayout.Scalar(2, 8),
            "int8_t" or "signedchar" => ArchiveLayout.Scalar(1, 1),
            "uint8_t" or "unsignedchar" => ArchiveLayout.Scalar(0, 1),
            "int16_t" or "short" => ArchiveLayout.Scalar(1, 2),
            "uint16_t" or "unsignedshort" or "char16_t" => ArchiveLayout.Scalar(0, 2),
            "int32_t" or "int" => ArchiveLayout.Scalar(1, 4),
            "uint32_t" or "unsigned" or "unsignedint" => ArchiveLayout.Scalar(0, 4),
            "int64_t" or "longlong" => ArchiveLayout.Scalar(1, 8),
            "uint64_t" or "unsignedlonglong" => ArchiveLayout.Scalar(0, 8),
            _ => null,
        };
        if (primitive is not null)
        {
            return primitive;
        }
        ArchiveSlot Slot(string key, string type) => new(key, Resolve(type));
        var (assetSchema, assetType) = shortName switch
        {
            "AssetRef<Material>" or "AssetRef<libe::Material>" or "AssetRef<::libe::Material>" =>
                (AssetReferenceDocument.SchemaName, "Material"),
            "AssetRef<DataAsset>" or "AssetRef<libe::DataAsset>" or "AssetRef<::libe::DataAsset>" =>
                (AssetReferenceDocument.SchemaName, "DataAsset"),
            "SharedPtr<Material>" or "SharedPtr<libe::Material>" or "SharedPtr<::libe::Material>" =>
                (AssetReferenceDocument.SharedSchemaName, "Material"),
            _ => (null, null),
        };
        if (assetSchema is not null)
        {
            return ArchiveLayout.Record(assetSchema, new ArchiveSlot(AssetReferenceDocument.Key,
                ArchiveLayout.Record(assetType!, Slot("type", "String"), Slot("guid", "String"))));
        }
        if (shortName == "Object")
        {
            return ArchiveLayout.Record("libe::Object");
        }
        var vector = Regex.Match(shortName, @"^Vector(?:(\d+)([fd])|<(float|double),(\d+)>)$");
        if (vector.Success)
        {
            var count = int.Parse(vector.Groups[1].Success ? vector.Groups[1].Value : vector.Groups[4].Value, CultureInfo.InvariantCulture);
            var scalar = vector.Groups[2].Success ? vector.Groups[2].Value == "f" ? "float" : "double" : vector.Groups[3].Value;
            return ArchiveLayout.Record("libe::Vector", Enumerable.Range(0, count).Select(index => Slot(index.ToString(CultureInfo.InvariantCulture), scalar)).ToArray());
        }
        var matrix = Regex.Match(shortName, @"^Matrix(?:(\d+)x(\d+)([fd])|<(float|double),(\d+),(\d+)>)$");
        if (matrix.Success)
        {
            var rows = int.Parse(matrix.Groups[1].Success ? matrix.Groups[1].Value : matrix.Groups[5].Value, CultureInfo.InvariantCulture);
            var columns = matrix.Groups[2].Success ? matrix.Groups[2].Value : matrix.Groups[6].Value;
            var scalar = matrix.Groups[3].Success ? matrix.Groups[3].Value == "f" ? "float" : "double" : matrix.Groups[4].Value;
            return ArchiveLayout.Record("libe::Matrix", Enumerable.Range(0, rows).Select(index => Slot(index.ToString(CultureInfo.InvariantCulture), $"Vector<{scalar},{columns}>")).ToArray());
        }
        var generic = Regex.Match(shortName, @"^(Quaternion|Transform|Color)(?:([fd])|<(float|double)>)$");
        if (generic.Success)
        {
            var scalar = generic.Groups[2].Success ? generic.Groups[2].Value == "f" ? "float" : "double" : generic.Groups[3].Value;
            var fields = generic.Groups[1].Value switch
            {
                "Quaternion" => new ArchiveSlot[]
                {
                    Slot("Imaginary", $"Vector<{scalar},3>"),
                    Slot("W", scalar),
                },
                "Transform" => new ArchiveSlot[]
                {
                    Slot("Position", $"Vector<{scalar},3>"),
                    Slot("Rotation", $"Quaternion<{scalar}>"),
                    Slot("Scale", $"Vector<{scalar},3>"),
                },
                _ => new ArchiveSlot[]
                {
                    Slot("R", scalar),
                    Slot("G", scalar),
                    Slot("B", scalar),
                    Slot("A", scalar),
                },
            };
            return ArchiveLayout.Record("libe::" + generic.Groups[1].Value, fields);
        }
        var type = m_types.GetValueOrDefault(name) ?? m_types.Values.SingleOrDefault(type => type.Name == name);
        if (type is null)
        {
            throw new InvalidDataException($"No cooking schema for native type '{name}'. Use fixed-width fields or a supported value codec.");
        }
        if (type.Enum is { } enumeration)
        {
            return ArchiveLayout.Scalar(enumeration.IsSigned ? (byte)1 : (byte)0, (byte)enumeration.Size);
        }
        if (type.IsValueType)
        {
            return ArchiveLayout.Record(type.QualifiedName, type.Fields.Select(field => FieldSlot(type, field)).ToArray());
        }
        var inherited = Resolve(type.BaseType ?? "libe::Object");
        if (type.Fields.IsEmpty)
        {
            return inherited;
        }
        var own = ArchiveLayout.Record("", type.Fields.Select(field => FieldSlot(type, field)).ToArray());
        return ArchiveLayout.Record(type.QualifiedName, [.. inherited.Fields, new(type.QualifiedName, own)]);
    }

    private ArchiveSlot FieldSlot(ReflectedType owner, ReflectedField field)
    {
        var spelling = field.Type.Replace(" ", "");
        var scope = owner.QualifiedName.Split("::")[..^1];
        for (var length = spelling.StartsWith("::", StringComparison.Ordinal) ? 0 : scope.Length; length >= 0; --length)
        {
            var candidate = string.Join("::", scope.Take(length).Append(spelling.TrimStart(':')));
            if (m_types.ContainsKey(candidate))
            {
                return new(field.Name, Resolve(candidate), field.FormerlySerializedAs);
            }
        }
        return new(field.Name, Resolve(spelling), field.FormerlySerializedAs);
    }
}
