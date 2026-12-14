using System.Collections.Immutable;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using BuildTool.Rules;
using HeaderTool;

namespace BuildTool.ProjectModel;

internal sealed class ManagedValueModel(EvaluatedProject project, EvaluatedConfiguration configuration,
    ImmutableArray<ManagedProjectModel> pairs, IReadOnlyDictionary<string, string> managedNames)
{
    private readonly Dictionary<string, ManagedStructDefinition> m_completed = new(StringComparer.Ordinal);
    private readonly HashSet<string> m_active = new(StringComparer.Ordinal);
    private readonly Dictionary<string, (ManagedProjectModel Pair, ReflectedType Type)> m_types = pairs
        .SelectMany(pair => pair.Module.ReflectedTypes.Where(type => type.IsValueType && !type.IsNativeOnly).Select(type => (Pair: pair, Type: type)))
        .ToDictionary(item => Key(item.Type.QualifiedName), StringComparer.Ordinal);
    private readonly Dictionary<string, (ManagedProjectModel Pair, BindingTypeMapping Mapping)> m_manual = pairs
        .SelectMany(pair => pair.Module.Definition.BindingMappings.Select(mapping => (Pair: pair, Mapping: mapping)))
        .ToDictionary(item => Key(item.Mapping.NativeType), StringComparer.Ordinal);
    private readonly Dictionary<string, (ManagedProjectModel Pair, ReflectedType Type)> m_enums = pairs
        .SelectMany(pair => pair.Module.ReflectedTypes.Where(type => type.Enum is not null).Select(type => (Pair: pair, Type: type)))
        .ToDictionary(item => Key(item.Type.QualifiedName), StringComparer.Ordinal);
    private readonly Dictionary<string, ManagedEnumDefinition> m_enumDefinitions = new(StringComparer.Ordinal);

    public static string Key(string name) => string.Concat(name.Where(character => !char.IsWhiteSpace(character))).TrimStart(':');

    public static ValueConversion Conversion(BindingTypeMapping mapping)
    {
        if (mapping.NativeBoundaryType is null || mapping.ManagedBoundaryType is null || mapping.NativeToBoundary is null ||
            mapping.NativeFromBoundary is null || mapping.ManagedToBoundary is null || mapping.ManagedFromBoundary is null ||
            mapping.BoundarySize <= 0 || mapping.Ownership != BindingOwnership.Value || mapping.IsObject ||
            mapping.NativeCleanup is not null || mapping.ManagedCleanup is not null || mapping.ManagedScopedArgument ||
            (mapping.Forms & (BindingValueForms.Value | BindingValueForms.ReturnValue)) !=
                (BindingValueForms.Value | BindingValueForms.ReturnValue))
        {
            throw new InvalidOperationException($"Struct field mapping {mapping.NativeType} requires unmanaged bidirectional value converters without cleanup.");
        }
        var contract = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(JsonSerializer.Serialize(mapping))))[..24];
        return new(mapping.ManagedType, mapping.NativeBoundaryType, mapping.ManagedBoundaryType,
            mapping.NativeToBoundary, mapping.NativeFromBoundary, mapping.ManagedToBoundary, mapping.ManagedFromBoundary,
            mapping.NativeHeader, mapping.BoundarySize, contract);
    }

    public IEnumerable<ManagedStructDefinition> For(ManagedProjectModel pair) => pair.Module.ReflectedTypes
        .Where(type => type.IsValueType && !type.IsNativeOnly && !m_manual.ContainsKey(Key(type.QualifiedName)))
        .Select(type => Resolve(type.QualifiedName));

    public IEnumerable<ManagedEnumDefinition> EnumsFor(ManagedProjectModel pair) => pair.Module.ReflectedTypes
        .Where(type => type.Enum is not null && !m_manual.ContainsKey(Key(type.QualifiedName)))
        .Select(type => ResolveEnum(type.QualifiedName));

    private string BindingHeader(ManagedProjectModel pair, string access) =>
        Path.Combine(project.Root, "Artifacts", "Generated", "Bindings", project.Target.Name, project.Platform,
            project.Architecture, configuration.Name.ToString(), "Native", pair.Module.Id, access + ".generated.h").Replace('\\', '/');

    private ManagedEnumDefinition ResolveEnum(string name)
    {
        if (m_enumDefinitions.TryGetValue(name, out var existing))
        {
            return existing;
        }
        var (pair, type) = m_enums[name];
        var info = type.Enum!;
        var managedName = managedNames[name];
        var access = EnumBindingGenerator.AccessName(name);
        var nativeAccess = "::libe::bindings::generated::" + access;
        var separator = managedName.LastIndexOf('.');
        var managedAccess = managedName[..(separator + 1)] + access;
        var contract = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(
            "enum-v1:" + name + ":" + info.ManagedScalar + ":" + JsonSerializer.Serialize(info.Values))))[..24];
        var conversion = new ValueConversion(managedName, nativeAccess + "::Wire", info.ManagedScalar,
            nativeAccess + "::ToBoundary", nativeAccess + "::FromBoundary", managedAccess + ".ToBoundary",
            managedAccess + ".FromBoundary", BindingHeader(pair, access), info.Size, contract);
        var result = new ManagedEnumDefinition(type, managedName, NativeHeader(pair, type), conversion);
        m_enumDefinitions.Add(name, result);
        return result;
    }

    private static string NativeHeader(ManagedProjectModel pair, ReflectedType type) =>
        Path.GetFullPath(type.Source, pair.Module.Directory).Replace('\\', '/');

    public ManagedStructDefinition Resolve(string name)
    {
        name = Key(name);
        if (m_completed.TryGetValue(name, out var existing))
        {
            return existing;
        }
        if (!m_active.Add(name))
        {
            throw new InvalidOperationException($"Recursive LIBESTRUCT value layout: {name}.");
        }
        try
        {
            var (pair, type) = m_types[name];
            if (!type.Functions.IsEmpty)
            {
                throw new InvalidOperationException($"{type.Source}:{type.Line}: LIBESTRUCT currently exposes fields; LIBEFUNCTION requires an Object-derived receiver.");
            }
            var fields = type.Fields.Select(field => BindField(pair, type, field)).ToImmutableArray();
            var access = StructBindingGenerator.AccessName(name);
            var managedName = managedNames[name];
            var header = BindingHeader(pair, access);
            var size = Math.Max(1, fields.Sum(field => (field.Size + 3) / 4)) * 4;
            var contract = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(
                "struct-v1:" + name + JsonSerializer.Serialize(fields.Select(field => new
                {
                    field.Name,
                    field.NativeType,
                    field.ManagedType,
                    field.Size,
                    Contract = field.Conversion?.ContractId,
                })))))[..24];
            var conversion = new ValueConversion(managedName, "::libe::bindings::generated::" + access + "::Wire",
                managedName + "." + access + "Wire", "::libe::bindings::generated::" + access + "::ToBoundary",
                "::libe::bindings::generated::" + access + "::FromBoundary", managedName + "." + access + "ToBoundary",
                managedName + "." + access + "FromBoundary", header, size, contract);
            var result = new ManagedStructDefinition(name, managedName, type.Source, NativeHeader(pair, type), fields, conversion);
            m_completed.Add(name, result);
            return result;
        }
        finally
        {
            m_active.Remove(name);
        }
    }

    public void AddDependencies(ManagedStructDefinition type, string consumer, ISet<string> references, ISet<string> inputs)
    {
        var provider = m_types[type.NativeName].Pair.Module.Id;
        if (!provider.Equals(consumer, StringComparison.OrdinalIgnoreCase))
        {
            references.Add(provider);
        }
        inputs.Add(type.NativeHeader);
        foreach (var field in type.Fields.Where(field => field.Conversion is not null))
        {
            var key = Key(field.NativeType);
            if (m_manual.TryGetValue(key, out var manual))
            {
                if (!manual.Mapping.ProviderModule.Equals(consumer, StringComparison.OrdinalIgnoreCase))
                {
                    references.Add(manual.Mapping.ProviderModule);
                }
                inputs.UnionWith(manual.Pair.MappingInputs);
            }
            else if (m_enums.ContainsKey(key))
            {
                AddDependencies(ResolveEnum(key), consumer, references, inputs);
            }
            else
            {
                AddDependencies(Resolve(key), consumer, references, inputs);
            }
        }
    }

    public void AddDependencies(ManagedEnumDefinition type, string consumer, ISet<string> references, ISet<string> inputs)
    {
        var provider = m_enums[type.Type.QualifiedName].Pair.Module.Id;
        if (!provider.Equals(consumer, StringComparison.OrdinalIgnoreCase))
        {
            references.Add(provider);
        }
        inputs.Add(type.NativeHeader);
    }

    private StructFieldDefinition BindField(ManagedProjectModel pair, ReflectedType owner, ReflectedField field)
    {
        var primitive = Key(field.Type) switch
        {
            "int" or "int32_t" or "std::int32_t" => ("int", 4),
            "uint32_t" or "std::uint32_t" or "unsignedint" => ("uint", 4),
            "int64_t" or "std::int64_t" => ("long", 8),
            "uint64_t" or "std::uint64_t" => ("ulong", 8),
            "int16_t" or "std::int16_t" => ("short", 2),
            "uint16_t" or "std::uint16_t" => ("ushort", 2),
            "int8_t" or "std::int8_t" => ("sbyte", 1),
            "uint8_t" or "std::uint8_t" => ("byte", 1),
            "char16_t" => ("char", 2),
            "float" => ("float", 4),
            "double" => ("double", 8),
            "bool" => ("bool", 1),
            _ => ("", 0),
        };
        if (primitive.Item2 != 0)
        {
            return new(field.Name, field.Type, primitive.Item1, field.Access, primitive.Item2);
        }
        var scope = owner.QualifiedName.Split("::")[..^1];
        for (var length = field.Type.StartsWith("::", StringComparison.Ordinal) ? 0 : scope.Length; length >= 0; --length)
        {
            var candidate = Key(string.Join("::", scope.Take(length).Append(field.Type.TrimStart(':'))));
            ValueConversion conversion;
            string provider;
            if (m_manual.TryGetValue(candidate, out var manual))
            {
                RequireDependency(pair, manual.Pair.Module.Id, owner, field);
                provider = manual.Mapping.ProviderModule;
                conversion = Conversion(manual.Mapping);
            }
            else if (m_types.TryGetValue(candidate, out var reflected))
            {
                provider = reflected.Pair.Module.Id;
                conversion = Resolve(candidate).Conversion;
            }
            else if (m_enums.TryGetValue(candidate, out var enumeration))
            {
                provider = enumeration.Pair.Module.Id;
                conversion = ResolveEnum(candidate).Conversion;
            }
            else
            {
                continue;
            }
            RequireDependency(pair, provider, owner, field);
            return new(field.Name, "::" + candidate, "global::" + conversion.ManagedType.Replace("global::", ""),
                field.Access, conversion.BoundarySize, conversion);
        }
        throw new InvalidOperationException($"{owner.Source}:{field.Line}: No bidirectional value mapping for LIBESTRUCT field {field.Type} {field.Name}.");
    }

    private void RequireDependency(ManagedProjectModel pair, string provider, ReflectedType owner, ReflectedField field)
    {
        var visited = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        bool Visit(string id)
        {
            return visited.Add(id) && (id.Equals(provider, StringComparison.OrdinalIgnoreCase) ||
                configuration.Modules[id].Dependencies.Any(Visit));
        }
        if (!Visit(pair.Module.Id))
        {
            throw new InvalidOperationException($"{owner.Source}:{field.Line}: Struct field provider {provider} must be a native dependency.");
        }
    }
}
