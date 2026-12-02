using BuildTool.Rules;

namespace LibeModules;

public sealed class Engine : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.Engine",
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        Role = ModuleRole.Runtime,
        GenerateReflection = true,
        PublicDependencies = ["libe.Assets", "libe.CoreObject", "libe.Numerics", "libe.Platform", "libe.RenderCore", "libe.SlateRhiRenderer"],
        PrivateDependencies = context.Platform switch
        {
            "Windows" => ["libe.WindowsPlatform", "ThirdParty.LibYaml"],
            "Linux" => ["libe.LinuxPlatform", "ThirdParty.LibYaml"],
            "MacOS" => ["libe.MacOSPlatform", "ThirdParty.LibYaml"],
            _ => throw new NotSupportedException($"Unsupported engine platform: {context.Platform}"),
        },
    };
}
