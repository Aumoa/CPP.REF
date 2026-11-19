using BuildTool.Rules;

namespace LibeModules;

public sealed class Engine : ModuleRules
{
    public override IReadOnlyDictionary<string, string> UnsupportedPlatforms => new Dictionary<string, string>
    {
        ["MacOS"] = "libe.Engine",
    };

    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.Engine",
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        Role = ModuleRole.Runtime,
        GenerateReflection = true,
        PublicDependencies = ["libe.CoreObject", "libe.Numerics", "libe.Platform", "libe.RenderCore", "libe.Slate", "libe.SlateRhiRenderer"],
        PrivateDependencies = context.Platform switch
        {
            "Windows" => ["libe.WindowsPlatform", "libe.Font", "ThirdParty.Abel"],
            "Linux" => ["libe.LinuxPlatform", "libe.Font", "ThirdParty.Abel"],
            _ => throw new NotSupportedException($"Unsupported engine platform: {context.Platform}"),
        },
    };
}
