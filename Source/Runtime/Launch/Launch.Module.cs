using BuildTool.Rules;

namespace LibeModules;

public sealed class Launch : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context)
    {
        var windowed = context.OutputKind == TargetOutputKind.WindowedExecutable;
        var android = context.Platform == "Android" && windowed;
        var ios = context.Platform is "iOS" or "iOSSimulator" && windowed;
        var mobile = android || ios;
        var windowsGui = context.Platform == "Windows" && windowed;
        return new()
        {
            Id = "libe.Launch",
            PublicIncludePaths = ["Public"],
            PrivateIncludePaths = ["Private"],
            TestPaths = ["Tests"],
            Role = ModuleRole.Runtime,
            PublicDependencies = mobile ? ["libe.Platform", "libe.Rhi"] : ["libe.Platform", "libe.ManagedHost"],
            PrivateDependencies = android ? ["libe.AndroidPlatform", "libe.VulkanRhi"]
                : ios ? ["libe.IOSPlatform", "libe.MetalRhi"] : ["libe.Engine"],
            OptionalPrivateDependencies = mobile ? ["libe.Engine"] : [],
            SourceDirectories = mobile ? [android ? "Entry/Android" : "Entry/iOS"]
                : ["Private", windowsGui ? "Entry/Windows" : "Entry/Console"],
            Frameworks = ios ? ["UIKit", "Foundation", "QuartzCore"] : [],
            PrivateDefinitions = context.Platform == "Windows" ? ["WIN32_LEAN_AND_MEAN", "NOMINMAX"] : [],
            SystemLibraries = windowsGui ? ["shell32.lib"] : [],
            LinkWholeArchive = true,
        };
    }
}
