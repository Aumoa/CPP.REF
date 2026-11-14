using BuildTool.Rules;

namespace LibeModules;

public sealed class Engine : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.Engine",
        Role = ModuleRole.Runtime,
        PublicDependencies = ["libe.Platform"],
        PrivateDependencies = context.Platform switch
        {
            "Windows" => ["libe.WindowsPlatform"],
            "Linux" => ["libe.LinuxPlatform"],
            _ => throw new NotSupportedException($"Unsupported engine platform: {context.Platform}"),
        },
    };
}
