using System.Reflection.Metadata;
using System.Reflection.PortableExecutable;
using System.Text.Json;
using libe;
using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.CSharp;

namespace BuildTool.Execution;

internal static class ManagedSceneSchemas
{
    public static CSharpCompilation Generate(CSharpCompilation compilation, CSharpParseOptions parse)
    {
        var actor = compilation.GetTypeByMetadataName("libe.Actor");
        var attribute = compilation.GetTypeByMetadataName("libe.PropertyAttribute");
        if (actor is null || attribute is null)
        {
            return compilation;
        }

        var declarations = new List<string>();
        var structs = new Dictionary<ITypeSymbol, ArchiveLayout>(SymbolEqualityComparer.Default);
        var visiting = new HashSet<ITypeSymbol>(SymbolEqualityComparer.Default);
        foreach (var type in Types(compilation.Assembly.GlobalNamespace))
        {
            if (type.IsAbstract || type.TypeKind != TypeKind.Class)
            {
                continue;
            }

            var hierarchy = new Stack<INamedTypeSymbol>();
            var current = type;
            while (current is not null && !SymbolEqualityComparer.Default.Equals(current, actor))
            {
                hierarchy.Push(current);
                current = current.BaseType;
            }
            if (current is null || hierarchy.Count == 0)
            {
                continue;
            }

            var fields = hierarchy.SelectMany(Members).ToArray();
            if (fields.Length == 0)
            {
                continue;
            }
            if (hierarchy.Any(owner => owner.IsGenericType))
            {
                throw new InvalidDataException($"Scene properties on generic Actor types are unsupported: {type}.");
            }

            var name = MetadataName(type);
            var schema = Record(name + ", " + compilation.AssemblyName, fields);
            using var data = new MemoryStream();
            using var writer = new BinaryWriter(data);
            schema.WriteDescriptor(writer);
            var value = JsonSerializer.Serialize(name + "\n" + Convert.ToBase64String(data.ToArray()));
            declarations.Add($"[assembly: global::System.Reflection.AssemblyMetadata(\"{ArchiveLayout.SceneMetadataKey}\", {value})]");
        }

        return declarations.Count == 0 ? compilation : compilation.AddSyntaxTrees(CSharpSyntaxTree.ParseText(
            string.Join("\n", declarations.Order(StringComparer.Ordinal)), parse, "ScenePropertySchemas.g.cs",
            System.Text.Encoding.UTF8));

        IEnumerable<ISymbol> Members(INamedTypeSymbol owner) => owner.GetMembers()
            .Where(member => member.GetAttributes().Any(data => SymbolEqualityComparer.Default.Equals(data.AttributeClass, attribute)))
            .OrderBy(member => member.MetadataName, StringComparer.Ordinal);

        ArchiveLayout Record(string name, ISymbol[] members)
        {
            var keys = new HashSet<string>(StringComparer.Ordinal);
            var fields = new List<ArchiveSlot>();
            foreach (var member in members)
            {
                var type = member switch
                {
                    IFieldSymbol { IsStatic: false, IsReadOnly: false, IsImplicitlyDeclared: false, RefKind: RefKind.None } field => field.Type,
                    IPropertySymbol { IsStatic: false, IsIndexer: false, RefKind: RefKind.None, GetMethod: not null,
                        SetMethod.IsInitOnly: false } property => property.Type,
                    _ => throw new InvalidDataException($"{member} must be a mutable instance field or a read/write property."),
                };
                if (!keys.Add(member.MetadataName))
                {
                    throw new InvalidDataException($"Duplicate scene property '{member.MetadataName}' on {name}.");
                }
                fields.Add(new(member.MetadataName, Value(type, member)));
            }
            return ArchiveLayout.Record(name, fields.ToArray());
        }

        ArchiveLayout Value(ITypeSymbol type, ISymbol member)
        {
            var scalar = type is INamedTypeSymbol { EnumUnderlyingType: { } underlying } ? underlying.SpecialType : type.SpecialType;
            var layout = scalar switch
            {
                SpecialType.System_Boolean => ArchiveLayout.Scalar(3, 1),
                SpecialType.System_String => ArchiveLayout.Scalar(4, 0),
                SpecialType.System_Single => ArchiveLayout.Scalar(2, 4),
                SpecialType.System_Double => ArchiveLayout.Scalar(2, 8),
                SpecialType.System_SByte => ArchiveLayout.Scalar(1, 1),
                SpecialType.System_Int16 => ArchiveLayout.Scalar(1, 2),
                SpecialType.System_Int32 => ArchiveLayout.Scalar(1, 4),
                SpecialType.System_Int64 => ArchiveLayout.Scalar(1, 8),
                SpecialType.System_Byte => ArchiveLayout.Scalar(0, 1),
                SpecialType.System_UInt16 => ArchiveLayout.Scalar(0, 2),
                SpecialType.System_UInt32 => ArchiveLayout.Scalar(0, 4),
                SpecialType.System_UInt64 => ArchiveLayout.Scalar(0, 8),
                _ => null,
            };
            if (layout is not null)
            {
                return layout;
            }
            if (type is INamedTypeSymbol { TypeKind: TypeKind.Struct, IsGenericType: false, IsRefLikeType: false } structure)
            {
                if (structs.TryGetValue(type, out var cached))
                {
                    return cached;
                }
                var fields = Members(structure).ToArray();
                if (fields.Length > 0)
                {
                    if (visiting.Count >= 30 || !visiting.Add(type))
                    {
                        throw new InvalidDataException($"Recursive or excessively nested scene property '{member}'.");
                    }
                    var record = Record(MetadataName(structure) + ", " + structure.ContainingAssembly.Name, fields);
                    visiting.Remove(type);
                    structs.Add(type, record);
                    return record;
                }
            }
            throw new InvalidDataException($"Unsupported scene property type '{type}' on '{member}'. Use a supported scalar, enum, or a struct with [Property] members.");
        }
    }

    private static IEnumerable<INamedTypeSymbol> Types(INamespaceOrTypeSymbol scope)
    {
        foreach (var type in scope.GetTypeMembers())
        {
            yield return type;
            foreach (var nested in Types(type))
            {
                yield return nested;
            }
        }
        if (scope is INamespaceSymbol space)
        {
            foreach (var child in space.GetNamespaceMembers())
            {
                foreach (var type in Types(child))
                {
                    yield return type;
                }
            }
        }
    }

    private static string MetadataName(INamedTypeSymbol type) => type.ContainingType is { } owner
        ? MetadataName(owner) + "+" + type.MetadataName
        : type.ContainingNamespace.IsGlobalNamespace
            ? type.MetadataName
            : type.ContainingNamespace.ToDisplayString() + "." + type.MetadataName;

    internal static Dictionary<string, ArchiveLayout> Read(IEnumerable<string> assemblies)
    {
        var schemas = new Dictionary<string, ArchiveLayout>(StringComparer.Ordinal);
        foreach (var path in assemblies)
        {
            using var file = File.OpenRead(path);
            using var pe = new PEReader(file);
            if (!pe.HasMetadata)
            {
                continue;
            }
            var metadata = pe.GetMetadataReader();
            if (!metadata.IsAssembly)
            {
                continue;
            }
            var assembly = metadata.GetAssemblyDefinition();
            foreach (var handle in assembly.GetCustomAttributes())
            {
                var attribute = metadata.GetCustomAttribute(handle);
                if (attribute.Constructor.Kind != HandleKind.MemberReference)
                {
                    continue;
                }
                var constructor = metadata.GetMemberReference((MemberReferenceHandle)attribute.Constructor);
                if (constructor.Parent.Kind != HandleKind.TypeReference)
                {
                    continue;
                }
                var reference = metadata.GetTypeReference((TypeReferenceHandle)constructor.Parent);
                if (!metadata.StringComparer.Equals(reference.Namespace, "System.Reflection") ||
                    !metadata.StringComparer.Equals(reference.Name, "AssemblyMetadataAttribute"))
                {
                    continue;
                }
                var value = metadata.GetBlobReader(attribute.Value);
                if (value.ReadUInt16() != 1 || value.ReadSerializedString() != ArchiveLayout.SceneMetadataKey)
                {
                    continue;
                }

                var entry = value.ReadSerializedString() ?? throw new InvalidDataException("Missing managed scene schema.");
                var separator = entry.IndexOf('\n');
                if (separator <= 0)
                {
                    throw new InvalidDataException("Invalid managed scene schema metadata.");
                }
                using var bytes = new MemoryStream(Convert.FromBase64String(entry[(separator + 1)..]));
                using var reader = new BinaryReader(bytes);
                var schema = ArchiveLayout.ReadDescriptor(reader);
                var name = entry[..separator] + ", " + metadata.GetString(assembly.Name);
                if (schema.Name != name || bytes.Position != bytes.Length)
                {
                    throw new InvalidDataException($"Invalid managed scene schema for '{name}'.");
                }
                schemas.Add(name, schema);
            }
        }
        return schemas;
    }
}
