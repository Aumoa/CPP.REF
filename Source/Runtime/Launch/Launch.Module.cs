using BuildTool.Rules;

namespace LibeModules;

public sealed class Launch : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context)
    {
        var windowed = context.OutputKind == TargetOutputKind.WindowedExecutable;
        var activity = context.Platform == "Android" && windowed;
        var windowsGui = context.Platform == "Windows" && windowed;
        return new()
        {
            Id = "libe.Launch",
            PublicIncludePaths = ["Public"],
            PrivateIncludePaths = ["Private"],
            TestPaths = ["Tests"],
            Role = ModuleRole.Runtime,
            PublicDependencies = activity ? ["libe.Platform", "libe.Rhi"] : ["libe.Platform", "libe.ManagedHost"],
            PrivateDependencies = activity ? ["libe.AndroidPlatform", "libe.VulkanRhi"] : ["libe.Engine"],
            SourceDirectories = activity ? ["Entry/Android"] : ["Private", windowsGui ? "Entry/Windows" : "Entry/Console"],
            PrivateDefinitions = context.Platform == "Windows" ? ["WIN32_LEAN_AND_MEAN", "NOMINMAX"] : [],
            SystemLibraries = windowsGui ? ["shell32.lib"] : [],
            LinkWholeArchive = true,
        };
    }
}
