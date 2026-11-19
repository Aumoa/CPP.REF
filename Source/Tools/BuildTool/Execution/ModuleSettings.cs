using BuildTool.ProjectModel;

namespace BuildTool.Execution;

internal sealed record ModuleSettings(string[] Includes, string[] Definitions, string[] DisabledWarnings)
{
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
                .Concat(exports.SelectMany(value => value.Definition.PublicDefinitions)).Distinct(StringComparer.Ordinal).ToArray(),
            module.Definition.DisabledWarnings.ToArray());
    }
}
