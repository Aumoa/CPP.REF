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
        SystemLibraries = ["X11", "Xrandr", "dl"],
    };
}
