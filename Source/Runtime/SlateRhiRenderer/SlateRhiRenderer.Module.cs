using BuildTool.Rules;

namespace LibeModules;

public sealed class SlateRhiRenderer : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.SlateRhiRenderer",
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        Role = ModuleRole.Runtime,
        PublicDependencies = ["libe.SlateCore"],
        Shaders =
        [
            new("../../../Assets/Shaders/SlateImage.hlsl", "VertexMain", "vs_6_0", "SlateImageVertex"),
            new("../../../Assets/Shaders/SlateImage.hlsl", "PixelMain", "ps_6_0", "SlateImagePixel"),
            new("../../../Assets/Shaders/SlateGlyph.hlsl", "VertexMain", "vs_6_0", "SlateGlyphVertex"),
            new("../../../Assets/Shaders/SlateGlyph.hlsl", "PixelMain", "ps_6_0", "SlateGlyphPixel"),
            // Metal's unoptimized scalar coverage shader can return zero; keep this
            // entry optimized in Debug as well as the normal optimized configurations.
            new("../../../Assets/Shaders/SlateGlyph.hlsl", "CoverageMain", "ps_6_0", "SlateGlyphCoverage")
            {
                OptimizeInDebug = context.Platform is "MacOS" or "iOS" or "iOSSimulator",
            },
            new("../../../Assets/Shaders/SlateImage.hlsl", "CoverageMain", "ps_6_0", "SlateCoveragePixel"),
            new("../../../Assets/Shaders/SlateColor.hlsl", "VertexMain", "vs_6_0", "SlateColorVertex"),
            new("../../../Assets/Shaders/SlateColor.hlsl", "PixelMain", "ps_6_0", "SlateColorPixel"),
        ],
    };
}
