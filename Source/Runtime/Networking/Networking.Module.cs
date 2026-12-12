using BuildTool.Rules;

namespace LibeModules;

public sealed class Networking : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.Networking",
        Role = ModuleRole.Runtime,
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        PublicDependencies = ["libe.Core"],
        PrivateDefinitions = context.Platform == "Windows" ? ["WIN32_LEAN_AND_MEAN", "NOMINMAX"] : [],
        SystemLibraries = context.Platform == "Windows" ? ["ws2_32.lib"] : [],
        // The only consumer may be a separately linked native game DLL.
        LinkWholeArchive = context.Platform == "Windows" && context.OutputKind == TargetOutputKind.WindowedExecutable,
    };
}
