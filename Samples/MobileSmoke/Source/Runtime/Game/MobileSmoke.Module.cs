using BuildTool.Rules;

namespace MobileSmokeModules;

public sealed class MobileSmoke : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context)
    {
        var app = context.OutputKind == TargetOutputKind.WindowedExecutable;
        var ios = context.Platform is "iOS" or "iOSSimulator";
        if (app && context.Platform != "Android" && !ios)
        {
            throw new InvalidOperationException("MobileSmokeApp requires Android or iOS. Use MobileSmoke for the console test.");
        }

        return new()
        {
            Id = "MobileSmoke.Game",
            Role = ModuleRole.Runtime,
            PublicIncludePaths = [],
            PrivateIncludePaths = ["Private"],
            TestPaths = [],
            PrivateDependencies = app ? ["libe.Launch"] : ["libe.Core"],
            PrivateDefinitions =
            [
                context.Platform == "Android" ? "LIBE_EXPECT_ANDROID=1" : "LIBE_EXPECT_ANDROID=0",
                ios ? "LIBE_EXPECT_IOS=1" : "LIBE_EXPECT_IOS=0",
                context.Platform == "iOSSimulator" ? "LIBE_EXPECT_SIMULATOR=1" : "LIBE_EXPECT_SIMULATOR=0",
                app ? "LIBE_SMOKE_APP=1" : "LIBE_SMOKE_APP=0",
            ],
            SystemLibraries = app && context.Platform == "Android" ? ["log"] : [],
            Shaders = app ?
            [
                new("../../../Assets/Shaders/Triangle.hlsl", "VertexMain", "vs_6_0", "TriangleVertex"),
                new("../../../Assets/Shaders/Triangle.hlsl", "PixelMain", "ps_6_0", "TrianglePixel"),
            ] : [],
        };
    }
}
