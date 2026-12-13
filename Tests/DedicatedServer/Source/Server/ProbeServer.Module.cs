using BuildTool.Rules;

public sealed class ProbeServer : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "Probe.Server",
        Role = ModuleRole.Runtime,
        PublicIncludePaths = [],
        PrivateIncludePaths = ["Private", "../Shared"],
        TestPaths = [],
        PrivateDependencies = ["libe.Launch", "libe.Engine", "libe.NetworkObjects"],
        SystemLibraries = context.Platform == "Windows" ? ["dbghelp.lib"] : [],
        ManagedReferences = ["libe.Engine"],
    };
}
