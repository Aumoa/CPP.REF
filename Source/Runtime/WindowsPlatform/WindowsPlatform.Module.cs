using BuildTool.Rules;

namespace LibeModules;

public sealed class WindowsPlatform : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.WindowsPlatform",
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        Role = ModuleRole.Runtime,
        PublicDependencies = ["libe.Platform"],
        PrivateDefinitions = ["WIN32_LEAN_AND_MEAN", "NOMINMAX"],
        SystemLibraries = ["user32.lib", "gdi32.lib", "imm32.lib", "ole32.lib", "shell32.lib", "uuid.lib"],
    };
}
