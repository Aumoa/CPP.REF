using System.Collections.Immutable;
using HeaderTool;
using BuildTool.Rules;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace BuildTool.ProjectModel;

internal static class ManagedClassModel
{
    private sealed record Identity(string ManagedName, string Provider, ReflectedType? Type, bool IsObject = false);

    public static ImmutableArray<ManagedProjectModel> Apply(EvaluatedProject project, EvaluatedConfiguration configuration,
        ImmutableArray<ManagedProjectModel> pairs)
    {
        var identities = new Dictionary<string, Identity>(StringComparer.Ordinal);
        var managedNames = new Dictionary<string, string>(StringComparer.Ordinal);
        static string Key(string name) => string.Concat(name.Where(character => !char.IsWhiteSpace(character))).TrimStart(':');
        foreach (var pair in pairs)
        {
            foreach (var mapping in pair.Module.Definition.BindingMappings)
            {
                identities.Add(Key(mapping.NativeType), new(mapping.ManagedType.Replace("global::", ""), mapping.ProviderModule, null, mapping.IsObject));
            }
        }
        foreach (var entry in identities)
        {
            managedNames.TryAdd(entry.Value.ManagedName, entry.Key);
        }
        var conversions = pairs.SelectMany(pair => pair.Module.Definition.BindingMappings.Select(mapping =>
            (Pair: pair, Mapping: mapping))).ToDictionary(item => Key(item.Mapping.NativeType), StringComparer.Ordinal);
        var reflectedNames = new HashSet<string>(StringComparer.Ordinal);
        foreach (var pair in pairs)
        {
            foreach (var type in pair.Module.ReflectedTypes)
            {
                var key = Key(type.QualifiedName);
                if (!reflectedNames.Add(key))
                {
                    throw new InvalidOperationException($"{pair.Module.RulesPath}: Duplicate reflected type {key}.");
                }
                if (type.IsNativeOnly || identities.ContainsKey(key))
                {
                    continue;
                }
                var name = string.Join('.', key.Split("::").Select((part, index) =>
                    index == 0 && part == "libe" ? part : char.ToUpperInvariant(part[0]) + part[1..]));
                if (managedNames.TryGetValue(name, out var other))
                {
                    throw new InvalidOperationException($"{pair.Module.RulesPath}: Managed type name collision: {key} and {other} map to {name}.");
                }
                managedNames.Add(name, key);
                identities.Add(key, new(name, pair.Module.Id, type));
            }
        }

        Identity? ResolveBase(ReflectedType type)
        {
            var spelling = type.BaseTypeSpelling ?? type.BaseType;
            if (spelling is null)
            {
                return null;
            }
            var scope = type.QualifiedName.Split("::")[..^1];
            for (var length = spelling.StartsWith("::", StringComparison.Ordinal) ? 0 : scope.Length; length >= 0; length--)
            {
                var candidate = string.Join("::", scope.Take(length).Append(spelling.TrimStart(':')));
                if (identities.TryGetValue(candidate, out var identity))
                {
                    return identity;
                }
            }
            return null;
        }
        var ancestry = new HashSet<string>(StringComparer.Ordinal);
        bool IsObject(Identity identity)
        {
            if (identity.Type is null)
            {
                return identity.IsObject;
            }
            if (!ancestry.Add(identity.Type.QualifiedName))
            {
                throw new InvalidOperationException($"Cyclic reflected inheritance at {identity.Type.QualifiedName}.");
            }
            var parent = ResolveBase(identity.Type);
            var result = parent is not null && IsObject(parent);
            ancestry.Remove(identity.Type.QualifiedName);
            return result;
        }

        var valueModel = new ManagedValueModel(project, configuration, pairs,
            identities.ToDictionary(item => item.Key, item => item.Value.ManagedName, StringComparer.Ordinal));
        var structDefinitions = pairs.SelectMany(valueModel.For).ToDictionary(type => type.NativeName, StringComparer.Ordinal);
        var enumDefinitions = pairs.SelectMany(valueModel.EnumsFor).ToDictionary(type => type.Type.QualifiedName, StringComparer.Ordinal);
        var byId = pairs.ToDictionary(pair => pair.Module.Id, StringComparer.OrdinalIgnoreCase);
        var result = ImmutableArray.CreateBuilder<ManagedProjectModel>();
        foreach (var pair in pairs)
        {
            var classes = ImmutableArray.CreateBuilder<ManagedClassDefinition>();
            var references = pair.References.ToHashSet(StringComparer.OrdinalIgnoreCase);
            var reachable = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            void Visit(string id)
            {
                if (!reachable.Add(id) || !byId.TryGetValue(id, out var dependency))
                {
                    return;
                }
                foreach (var next in dependency.Module.Dependencies)
                {
                    Visit(next);
                }
            }
            Visit(pair.Module.Id);
            var mappingInputs = pair.MappingInputs.ToHashSet(StringComparer.Ordinal);
            (string Type, ValueConversion? Conversion, ObjectConversion? Object) BindValue(string spelling, ReflectedType owner, int line, bool returns)
            {
                var readOnly = spelling.StartsWith("const ", StringComparison.Ordinal) && spelling.EndsWith('&');
                var valueName = readOnly ? spelling[6..^1] : spelling;
                if (valueName is "int" or "float" or "bool" || (returns && valueName == "void"))
                {
                    if (readOnly)
                    {
                        throw new InvalidOperationException($"{owner.Source}:{line}: Read-only reference parameters currently require a manual value mapping.");
                    }
                    return (spelling, null, null);
                }
                var compact = Key(valueName);
                var smart = System.Text.RegularExpressions.Regex.Match(compact, @"^(?:(?:::)?libe::)?(SharedPtr|SharedRef)<([\w:]+)>$");
                if (smart.Success)
                {
                    var requested = smart.Groups[2].Value;
                    var ownerScope = owner.QualifiedName.Split("::")[..^1];
                    for (var length = requested.StartsWith("::", StringComparison.Ordinal) ? 0 : ownerScope.Length; length >= 0; length--)
                    {
                        var candidate = string.Join("::", ownerScope.Take(length).Append(requested.TrimStart(':')));
                        if (!identities.TryGetValue(candidate, out var objectType) || !IsObject(objectType))
                        {
                            continue;
                        }
                        if (!reachable.Contains(objectType.Provider))
                        {
                            throw new InvalidOperationException($"{owner.Source}:{line}: Object provider {objectType.Provider} must be a native dependency.");
                        }
                        if (!objectType.Provider.Equals(pair.Module.Id, StringComparison.OrdinalIgnoreCase))
                        {
                            references.Add(objectType.Provider);
                        }
                        string header;
                        if (objectType.Type is { } reflected)
                        {
                            header = Path.GetFullPath(reflected.Source, byId[objectType.Provider].Module.Directory).Replace('\\', '/');
                        }
                        else
                        {
                            var declaration = conversions[Key(candidate)];
                            if (!reachable.Contains(declaration.Pair.Module.Id))
                            {
                                throw new InvalidOperationException($"{owner.Source}:{line}: Object mapping declaration must be a native dependency.");
                            }
                            mappingInputs.UnionWith(declaration.Pair.MappingInputs);
                            header = declaration.Mapping.NativeHeader;
                        }
                        var native = "::libe::" + smart.Groups[1].Value + "<::" + candidate + ">";
                        return (readOnly ? "const " + native + "&" : native, null,
                            new ObjectConversion(candidate, objectType.ManagedName, smart.Groups[1].Value == "SharedRef", header));
                    }
                    throw new InvalidOperationException($"{owner.Source}:{line}: No Object mapping for {requested}.");
                }
                var scope = owner.QualifiedName.Split("::")[..^1];
                for (var length = valueName.StartsWith("::", StringComparison.Ordinal) ? 0 : scope.Length; length >= 0; length--)
                {
                    var candidate = string.Join("::", scope.Take(length).Append(valueName.TrimStart(':')));
                    if (structDefinitions.TryGetValue(Key(candidate), out var structure))
                    {
                        var provider = identities[Key(candidate)].Provider;
                        if (!reachable.Contains(provider))
                        {
                            throw new InvalidOperationException($"{owner.Source}:{line}: Struct provider {provider} must be a native dependency.");
                        }
                        valueModel.AddDependencies(structure, pair.Module.Id, references, mappingInputs);
                        var nativeStruct = "::" + structure.NativeName;
                        return (readOnly ? "const " + nativeStruct + "&" : nativeStruct, structure.Conversion, null);
                    }
                    if (enumDefinitions.TryGetValue(candidate, out var enumeration))
                    {
                        var provider = identities[candidate].Provider;
                        if (!reachable.Contains(provider))
                        {
                            throw new InvalidOperationException($"{owner.Source}:{line}: Enum provider {provider} must be a native dependency.");
                        }
                        valueModel.AddDependencies(enumeration, pair.Module.Id, references, mappingInputs);
                        var nativeEnum = "::" + candidate;
                        return (readOnly ? "const " + nativeEnum + "&" : nativeEnum, enumeration.Conversion, null);
                    }
                    if (!conversions.TryGetValue(Key(candidate), out var item))
                    {
                        continue;
                    }
                    var mapping = item.Mapping;
                    void Error(string message) => throw new InvalidOperationException($"{pair.Module.Directory}/{owner.Source}:{line}: {message}");
                    if (!reachable.Contains(item.Pair.Module.Id) || !reachable.Contains(mapping.ProviderModule))
                    {
                        Error($"Value mapping provider {mapping.ProviderModule} and declaring module {item.Pair.Module.Id} must be native dependencies.");
                    }
                    var form = returns ? BindingValueForms.ReturnValue : readOnly ? BindingValueForms.ReadOnlyReference : BindingValueForms.Value;
                    if (mapping.NativeBoundaryType is null || mapping.BoundarySize <= 0 || mapping.BoundarySize > int.MaxValue - 3 ||
                        mapping.Ownership != BindingOwnership.Value || mapping.IsObject ||
                        mapping.NativeCleanup is not null || mapping.ManagedCleanup is not null || (mapping.Forms & form) == 0 ||
                        mapping.ManagedScopedArgument && form == BindingValueForms.ReturnValue)
                    {
                        Error($"Mapping {mapping.NativeType} requires complete value converters, a positive BoundarySize and support for {form}; resource cleanup/object ownership is not supported by value calls.");
                    }
                    if (!mapping.ProviderModule.Equals(pair.Module.Id, StringComparison.OrdinalIgnoreCase))
                    {
                        references.Add(mapping.ProviderModule);
                    }
                    mappingInputs.UnionWith(item.Pair.MappingInputs);
                    var contract = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(JsonSerializer.Serialize(mapping))))[..24];
                    var conversion = new ValueConversion(mapping.ManagedType, mapping.NativeBoundaryType!, mapping.ManagedBoundaryType!,
                        mapping.NativeToBoundary!, mapping.NativeFromBoundary!, mapping.ManagedToBoundary!, mapping.ManagedFromBoundary!,
                        mapping.NativeHeader, mapping.BoundarySize, contract, mapping.ManagedScopedArgument);
                    var native = "::" + Key(mapping.NativeType);
                    return (readOnly ? "const " + native + "&" : native, conversion, null);
                }
                throw new InvalidOperationException($"{pair.Module.Directory}/{owner.Source}:{line}: No callable value mapping for {spelling}.");
            }
            foreach (var type in pair.Module.ReflectedTypes)
            {
                if (type.IsValueType || type.Enum is not null)
                {
                    continue;
                }
                var identity = identities[Key(type.QualifiedName)];
                if (identity.Type != type || identity.Provider != pair.Module.Id)
                {
                    continue;
                }
                string? baseName = null;
                if (type.BaseType is not null)
                {
                    var spelling = type.BaseTypeSpelling ?? type.BaseType;
                    var baseIdentity = ResolveBase(type);
                    if (baseIdentity is null)
                    {
                        throw new InvalidOperationException($"{pair.Module.Directory}/{type.Source}:{type.Line}: No managed type mapping for base {spelling} of {type.QualifiedName}.");
                    }
                    if (!reachable.Contains(baseIdentity.Provider))
                    {
                        throw new InvalidOperationException($"{pair.Module.RulesPath}: Base type provider {baseIdentity.Provider} is not a native dependency of {pair.Module.Id}.");
                    }
                    baseName = baseIdentity.ManagedName;
                    if (!baseIdentity.Provider.Equals(pair.Module.Id, StringComparison.OrdinalIgnoreCase))
                    {
                        references.Add(baseIdentity.Provider);
                    }
                }
                var isObject = IsObject(identity);
                if (!type.Functions.IsEmpty && !isObject)
                {
                    throw new InvalidOperationException($"{pair.Module.Directory}/{type.Source}:{type.Functions[0].Line}: LIBEFUNCTION bindings require an Object-derived class.");
                }
                classes.Add(new(type.QualifiedName, identity.ManagedName, baseName, type.IsFinal, isObject, type.Source)
                {
                    ManagedAssembly = pair.AssemblyName,
                    Functions = type.Functions.Select(function =>
                    {
                        var spelling = function.ReturnType;
                        var prefix = spelling.StartsWith("::libe::Task<", StringComparison.Ordinal) ? "::libe::Task<" :
                            spelling.StartsWith("libe::Task<", StringComparison.Ordinal) ? "libe::Task<" :
                            spelling.StartsWith("Task<", StringComparison.Ordinal) ? "Task<" : null;
                        var taskResult = prefix is not null ? spelling[prefix.Length..^1] : null;
                        var tokens = function.Parameters.Count(parameter =>
                            parameter.Type is "CancellationToken" or "libe::CancellationToken" or "::libe::CancellationToken");
                        if (tokens > 1 || (tokens != 0 && taskResult is null) ||
                            (taskResult is not null && (function.IsVirtual || function.PropertyName is not null)))
                        {
                            throw new InvalidOperationException($"{type.Source}:{function.Line}: Task bindings are nonvirtual methods and accept at most one CancellationToken.");
                        }

                        var returns = BindValue(taskResult ?? spelling, type, function.Line, true);
                        return function with
                        {
                            ReturnType = taskResult is not null ? $"::libe::Task<{returns.Type}>" : returns.Type,
                            TaskResultType = taskResult is not null ? returns.Type : null,
                            ReturnConversion = returns.Conversion,
                            ReturnObject = returns.Object,
                            Parameters = function.Parameters.Select(parameter =>
                            {
                                if (parameter.Type is "CancellationToken" or "libe::CancellationToken" or "::libe::CancellationToken")
                                {
                                    return parameter with
                                    {
                                        Type = "::libe::CancellationToken",
                                        IsCancellationToken = true,
                                    };
                                }

                                var value = BindValue(parameter.Type, type, function.Line, false);
                                return parameter with
                                {
                                    Type = value.Type,
                                    Conversion = value.Conversion,
                                    ObjectConversion = value.Object,
                                };
                            }).ToImmutableArray(),
                        };
                    }).ToImmutableArray(),
                });
            }
            var structs = valueModel.For(pair).ToImmutableArray();
            foreach (var structure in structs)
            {
                valueModel.AddDependencies(structure, pair.Module.Id, references, mappingInputs);
            }
            result.Add(pair with
            {
                Classes = classes.ToImmutable(),
                Structs = structs,
                Enums = valueModel.EnumsFor(pair).ToImmutableArray(),
                MappingInputs = mappingInputs.Order(StringComparer.Ordinal).ToImmutableArray(),
                References = references.Order(StringComparer.Ordinal).ToImmutableArray(),
            });
        }
        var projects = result.ToImmutable();
        var definitions = projects.SelectMany(pair => pair.Classes).ToDictionary(type => type.ManagedName, StringComparer.Ordinal);
        var completed = new Dictionary<string, ManagedClassDefinition>(StringComparer.Ordinal);
        ManagedClassDefinition Complete(ManagedClassDefinition type)
        {
            if (completed.TryGetValue(type.ManagedName, out var existing))
            {
                return existing;
            }
            var slots = type.BaseType is not null && definitions.TryGetValue(type.BaseType, out var parent)
                ? Complete(parent).VirtualSlots.ToList() : [];
            var overrides = ImmutableSortedSet.CreateBuilder<string>(StringComparer.Ordinal);
            var functions = type.Functions.Select(function =>
            {
                var index = slots.FindIndex(slot => slot.Function.Name == function.Name &&
                    slot.Function.IsConst == function.IsConst && slot.Function.Parameters.Select(parameter => parameter.Type)
                        .SequenceEqual(function.Parameters.Select(parameter => parameter.Type)));
                if (index < 0 && slots.Any(slot => slot.Function.Name == function.Name && NativeVirtualGenerator.CanOverride(slot.Function)))
                {
                    throw new InvalidOperationException($"{type.Source}:{function.Line}: Inherited virtual overloads for {function.Name} are not supported.");
                }
                if (index >= 0)
                {
                    var inherited = slots[index].Function;
                    if (inherited.IsFinal)
                    {
                        throw new InvalidOperationException($"{type.Source}:{function.Line}: Cannot override final function {function.Name}.");
                    }
                    function = function with
                    {
                        IsVirtual = true,
                    };
                    if (NativeVirtualGenerator.CanOverride(inherited))
                    {
                        var inheritedName = inherited.GetManagedName();
                        if (function.ManagedNameOverride is not null && function.ManagedNameOverride != inheritedName)
                        {
                            throw new InvalidOperationException(
                                $"{type.Source}:{function.Line}: LIBEFUNCTION override {function.Name} must retain the inherited C# name {inheritedName}.");
                        }
                        function = function with
                        {
                            ManagedNameOverride = inherited.ManagedNameOverride,
                        };
                        overrides.Add(function.Name);
                    }
                    slots[index] = new(type.NativeName, function)
                    {
                        BaseBindings = slots[index].BaseBindings.Add(new(slots[index].DeclaringType,
                            inherited.GetBindingName(slots[index].DeclaringType), inherited.IsPureVirtual)),
                    };
                }
                else if (function.IsVirtual)
                {
                    slots.Add(new(type.NativeName, function));
                }
                return function;
            }).ToImmutableArray();
            var resolved = type with
            {
                Functions = functions,
                VirtualSlots = slots.ToImmutableArray(),
                ManagedOverrides = overrides.ToImmutable(),
            };
            PropertyModel.Create(resolved);
            completed.Add(type.ManagedName, resolved);
            return resolved;
        }
        return projects.Select(pair => pair with
        {
            Classes = pair.Classes.Select(Complete).ToImmutableArray(),
        }).ToImmutableArray();
    }
}
