using BuildTool.Rules;

namespace LibeModules;

public sealed class LinuxPlatform : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.LinuxPlatform",
        Role = ModuleRole.Runtime,
        PublicDependencies = ["libe.Platform"],
        SystemLibraries = ["X11"],
    };
}
