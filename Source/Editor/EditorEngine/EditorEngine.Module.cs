using BuildTool.Rules;

namespace LibeModules;

public sealed class EditorEngine : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.EditorEngine",
        Role = ModuleRole.Editor,
        PrivateDependencies = ["libe.Launch"],
    };
}
