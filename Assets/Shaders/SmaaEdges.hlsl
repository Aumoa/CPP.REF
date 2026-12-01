#define LIBE_SMAA_EDGES 1
#include "Smaa.hlsli"

float4 PixelMain(SmaaVertexOutput input) : SV_Target0
{
    const float2 local = input.Position.xy - Pass.Viewport.xy;
    if (any(local < 1.0) || any(local >= Pass.Viewport.zw - 1.0))
    {
        return 0.0;
    }
    const float2 uv = input.Position.xy * Pass.Metrics.xy;
    float4 offsets[3];
    SMAAEdgeDetectionVS(uv, offsets);
    return float4(SMAAColorEdgeDetectionPS(uv, offsets, Input0), 0.0, 0.0);
}
