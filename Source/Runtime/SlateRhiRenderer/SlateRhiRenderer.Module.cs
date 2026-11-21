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
        Shaders = context.Platform == "MacOS" ?
        [
            new("../../../Assets/Shaders/SlateColor.metal", "", "metal-library", "SlateColorLibrary"),
            new("../../../Assets/Shaders/SlateImage.metal", "", "metal-library", "SlateImageLibrary"),
            new("../../../Assets/Shaders/SlateGlyph.metal", "", "metal-library", "SlateGlyphLibrary"),
        ] :
        [
            new("../../../Assets/Shaders/SlateGlyph.hlsl", "VertexMain", "vs_6_0", "SlateGlyphVertex"),
            new("../../../Assets/Shaders/SlateGlyph.hlsl", "PixelMain", "ps_6_0", "SlateGlyphPixel"),
            new("../../../Assets/Shaders/SlateImage.hlsl", "VertexMain", "vs_6_0", "SlateImageVertex"),
            new("../../../Assets/Shaders/SlateImage.hlsl", "PixelMain", "ps_6_0", "SlateImagePixel"),
            new("../../../Assets/Shaders/SlateColor.hlsl", "VertexMain", "vs_6_0", "SlateColorVertex"),
            new("../../../Assets/Shaders/SlateColor.hlsl", "PixelMain", "ps_6_0", "SlateColorPixel"),
        ],
    };
}
