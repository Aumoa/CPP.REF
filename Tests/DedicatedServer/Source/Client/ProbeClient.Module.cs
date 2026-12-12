using BuildTool.Rules;

public sealed class ProbeClient : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "Probe.Client",
        Role = ModuleRole.Runtime,
        PublicIncludePaths = [],
        PrivateIncludePaths = ["Private", "../Shared"],
        TestPaths = [],
        PrivateDependencies = ["libe.NetworkObjects"],
    };
}
