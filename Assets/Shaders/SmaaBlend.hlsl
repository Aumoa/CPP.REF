#define LIBE_SMAA_BLEND 1
#include "Smaa.hlsli"

float4 PixelMain(SmaaVertexOutput input) : SV_Target0
{
    const float2 uv = input.Position.xy * Pass.Metrics.xy;
    float4 offset;
    SMAANeighborhoodBlendingVS(uv, offset);
    return SMAANeighborhoodBlendingPS(uv, offset, Input0, Input1);
}
