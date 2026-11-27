using BuildTool.ProjectModel;

namespace BuildTool.Execution;

internal sealed record ModuleSettings(string[] Includes, string[] Definitions, string[] DisabledWarnings)
{
    public string? ForcedInclude { get; init; }

    public static ModuleSettings For(EvaluatedConfiguration configuration, EvaluatedModule module)
    {
        var exports = new List<EvaluatedModule>();
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);

        void Visit(string id)
        {
            if (!seen.Add(id))
            {
                return;
            }

            var dependency = configuration.Modules[id];
            exports.Add(dependency);
            foreach (var next in dependency.Definition.PublicDependencies)
            {
                Visit(next);
            }
        }

        foreach (var id in module.Dependencies)
        {
            Visit(id);
        }

        // A reflected module needs the object metadata API even when CoreObject is reached
        // through a private edge; this does not export that dependency to its consumers.
        if (module.Definition.GenerateReflection && !module.Id.Equals("libe.CoreObject", StringComparison.OrdinalIgnoreCase))
        {
            Visit("libe.CoreObject");
        }

        return new(
            module.PublicIncludes.Concat(module.PrivateIncludes)
                .Concat(exports.SelectMany(value => value.PublicIncludes)).Distinct(StringComparer.Ordinal).ToArray(),
            module.Definition.PublicDefinitions.Concat(module.Definition.PrivateDefinitions)
                .Concat(new[]
                {
                    "LIBE_BUILD_DEBUG=" + (configuration.Name == BuildTool.Rules.BuildConfiguration.Debug ? "1" : "0"),
                    "LIBE_BUILD_RELEASE=" + (configuration.Name == BuildTool.Rules.BuildConfiguration.Release ? "1" : "0"),
                    "LIBE_EDITOR=" + (configuration.Modules.Values.Any(value => value.Definition.Role == BuildTool.Rules.ModuleRole.Editor) ? "1" : "0"),
                })
                .Concat(exports.SelectMany(value => value.Definition.PublicDefinitions)).Distinct(StringComparer.Ordinal).ToArray(),
            module.Definition.DisabledWarnings.ToArray())
        {
            ForcedInclude = FindCoreBuildHeader(configuration, module),
        };
    }

    private static string? FindCoreBuildHeader(EvaluatedConfiguration configuration, EvaluatedModule module)
    {
        if (module.IsThirdParty || !configuration.Modules.TryGetValue("libe.Core", out var core))
        {
            return null;
        }

        var visited = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        bool ReachesCore(EvaluatedModule candidate)
        {
            return candidate.Id.Equals(core.Id, StringComparison.OrdinalIgnoreCase) ||
                (visited.Add(candidate.Id) && candidate.Dependencies.Any(id => ReachesCore(configuration.Modules[id])));
        }

        return ReachesCore(module) ? Path.Combine(core.Directory, "Public", "CoreBuild.h") : null;
    }
}
