#include "Smaa.hlsli"

float4 PixelMain(SmaaVertexOutput input) : SV_Target0
{
    const float2 uv = input.Position.xy * Pass.Metrics.xy;
    float2 pixel;
    float4 offsets[3];
    SMAABlendingWeightCalculationVS(uv, pixel, offsets);
    return SMAABlendingWeightCalculationPS(uv, pixel, offsets, Input0, Input1, Input2, 0.0);
}
