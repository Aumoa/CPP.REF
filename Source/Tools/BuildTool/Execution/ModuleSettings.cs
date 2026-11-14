using BuildTool.ProjectModel;

namespace BuildTool.Execution;

internal sealed record ModuleSettings(string[] Includes, string[] Definitions)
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

        return new(
            module.PublicIncludes.Concat(module.PrivateIncludes)
                .Concat(exports.SelectMany(value => value.PublicIncludes)).Distinct(StringComparer.Ordinal).ToArray(),
            module.Definition.PublicDefinitions.Concat(module.Definition.PrivateDefinitions)
                .Concat(exports.SelectMany(value => value.Definition.PublicDefinitions)).Distinct(StringComparer.Ordinal).ToArray());
    }
}
