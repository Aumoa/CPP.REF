using BuildTool.Rules;

namespace LibeModules;

public sealed class SlateCore : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.SlateCore",
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        Role = ModuleRole.Runtime,
        PublicDependencies = ["libe.RenderCore"],
        Shaders =
        [
            new("../../../Assets/Shaders/SlateColor.hlsl", "VertexMain", "vs_6_0", "SlateColorVertex"),
            new("../../../Assets/Shaders/SlateColor.hlsl", "PixelMain", "ps_6_0", "SlateColorPixel"),
        ],
    };
}
