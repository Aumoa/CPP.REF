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
        PrivateDefinitions = ["WIN32_LEAN_AND_MEAN", "NOMINMAX", "PLATFORM_API=LIBE_HOST_API"],
        SourceDirectories = context.TargetType == TargetType.Server ? [] : ["Private"],
        SourceFiles = context.TargetType == TargetType.Server
            ? ["Private/WindowsPlatformProcess.cpp", "Private/WindowsPlatformLibrary.cpp"]
            : [],
        SystemLibraries = context.TargetType == TargetType.Server ? [] : ["user32.lib", "gdi32.lib", "imm32.lib", "ole32.lib", "shell32.lib", "uuid.lib"],
    };
}
