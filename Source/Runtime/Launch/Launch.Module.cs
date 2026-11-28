using BuildTool.Rules;

namespace LibeModules;

public sealed class Launch : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.Launch",
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        Role = ModuleRole.Runtime,
        PublicDependencies = ["libe.Platform", "libe.ManagedHost"],
        PrivateDependencies = ["libe.Engine"],
        SourceDirectories =
        [
            "Private",
            context.Platform == "Windows" && context.OutputKind == TargetOutputKind.WindowedExecutable
                ? "Entry/Windows"
                : "Entry/Console",
        ],
        PrivateDefinitions = context.Platform == "Windows" ? ["WIN32_LEAN_AND_MEAN", "NOMINMAX"] : [],
        SystemLibraries = context.Platform == "Windows" && context.OutputKind == TargetOutputKind.WindowedExecutable
            ? ["shell32.lib"] : [],
        LinkWholeArchive = true,
    };
}
