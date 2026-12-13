using BuildTool.Rules;

namespace MobileSmokeModules;

public sealed class MobileSmoke : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context)
    {
        var activity = context.OutputKind == TargetOutputKind.WindowedExecutable;
        if (activity && context.Platform != "Android")
        {
            throw new InvalidOperationException("MobileSmokeApp requires Android. Use MobileSmoke for the console test.");
        }

        return new()
        {
            Id = "MobileSmoke.Game",
            Role = ModuleRole.Runtime,
            PublicIncludePaths = [],
            PrivateIncludePaths = ["Private"],
            TestPaths = [],
            PrivateDependencies = activity ? ["libe.Launch"] : ["libe.Core"],
            PrivateDefinitions =
            [
                context.Platform == "Android" ? "LIBE_EXPECT_ANDROID=1" : "LIBE_EXPECT_ANDROID=0",
                context.Platform is "iOS" or "iOSSimulator" ? "LIBE_EXPECT_IOS=1" : "LIBE_EXPECT_IOS=0",
                context.Platform == "iOSSimulator" ? "LIBE_EXPECT_SIMULATOR=1" : "LIBE_EXPECT_SIMULATOR=0",
                activity ? "LIBE_SMOKE_ACTIVITY=1" : "LIBE_SMOKE_ACTIVITY=0",
            ],
            SystemLibraries = activity ? ["log"] : [],
        };
    }
}
