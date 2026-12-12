using BuildTool.Rules;

namespace LibeModules;

public sealed class MacOSPlatform : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.MacOSPlatform",
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        Role = ModuleRole.Runtime,
        PublicDependencies = ["libe.Platform"],
        SourceDirectories = context.TargetType == TargetType.Server ? [] : ["Private"],
        SourceFiles = context.TargetType == TargetType.Server
            ? ["Private/MacOSPlatformProcess.cpp", "Private/MacOSPlatformLibrary.cpp"]
            : [],
        Frameworks = context.TargetType == TargetType.Server ? [] : ["Cocoa", "CoreGraphics", "UniformTypeIdentifiers"],
    };
}
