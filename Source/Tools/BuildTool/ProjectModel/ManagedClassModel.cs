using System.Collections.Immutable;
using HeaderTool;

namespace BuildTool.ProjectModel;

internal static class ManagedClassModel
{
    private sealed record Identity(string ManagedName, string Provider, ReflectedType? Type, bool IsObject = false);

    public static ImmutableArray<ManagedProjectModel> Apply(ImmutableArray<ManagedProjectModel> pairs)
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
                if (identities.ContainsKey(key))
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
            foreach (var type in pair.Module.ReflectedTypes)
            {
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
                classes.Add(new(type.QualifiedName, identity.ManagedName, baseName, type.IsFinal, IsObject(identity), type.Source));
            }
            result.Add(pair with
            {
                Classes = classes.ToImmutable(),
                References = references.Order(StringComparer.Ordinal).ToImmutableArray(),
            });
        }
        return result.ToImmutable();
    }
}
