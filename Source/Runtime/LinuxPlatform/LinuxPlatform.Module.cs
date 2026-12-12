using BuildTool.Rules;

namespace LibeModules;

public sealed class LinuxPlatform : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.LinuxPlatform",
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        Role = ModuleRole.Runtime,
        PublicDependencies = ["libe.Platform"],
        SourceDirectories = context.TargetType == TargetType.Server ? [] : ["Private"],
        SourceFiles = context.TargetType == TargetType.Server
            ? ["Private/LinuxPlatformProcess.cpp", "Private/LinuxPlatformLibrary.cpp"]
            : [],
        SystemLibraries = context.TargetType == TargetType.Server ? ["dl"] : ["X11", "Xrandr", "dl"],
    };
}
