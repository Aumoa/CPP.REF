using BuildTool.Rules;

namespace LibeModules;

public sealed class EditorEngine : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.EditorEngine",
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        Role = ModuleRole.Editor,
        ManagedReferences = ["libe.Engine"],
        PrivateDependencies = ["libe.Launch", "libe.SlateCore"],
    };
}
