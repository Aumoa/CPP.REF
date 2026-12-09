#include "ShaderPlatform.hlsli"
#include "ExposureEncoding.hlsli"

struct BloomConstants
{
    float4 SourceView;
    float2 InverseDestinationSize;
    float ExposureScale;
    float ExposureSlot;
};

LIBE_PUSH_CONSTANT(BloomConstants, Pass, 0);
LIBE_BINDING(0, 0) Texture2D<float4> Input : register(t0);
LIBE_BINDING(1, 0) SamplerState LinearClamp : register(s0);
LIBE_BINDING(2, 0) Texture2D<float4> Secondary : register(t1);

float3 ExtractHighlight(int2 pixel, float exposureScale)
{
    const float3 scene = max(Input.Load(int3(pixel, 0)).rgb, 0.0);
    const float peak = max(scene.r, max(scene.g, scene.b)) * exposureScale;
    const float threshold = 1.0;
    const float knee = 0.25;
    const float soft = saturate((peak - (threshold - knee)) / (2.0 * knee));
    const float contribution = max(peak - threshold, knee * soft * soft);
    return scene * (contribution / max(peak, 0.00001));
}

float4 PrefilterPixel(float4 position : SV_Position) : SV_Target0
{
    const float exposureScale = Pass.ExposureScale > 0.0 ? Pass.ExposureScale :
        exp2(Secondary.Load(int3(int(Pass.ExposureSlot), 0, 0)).r - kExposureEncodingOffset);
    const int2 first = int2(Pass.SourceView.xy) + 2 * int2(position.xy);
    const int2 last = int2(Pass.SourceView.xy + Pass.SourceView.zw) - 1;
    // Threshold each tap before averaging so small HDR highlights survive downsampling.
    const float3 highlights = ExtractHighlight(first, exposureScale) +
        ExtractHighlight(min(first + int2(1, 0), last), exposureScale) +
        ExtractHighlight(min(first + int2(0, 1), last), exposureScale) +
        ExtractHighlight(min(first + int2(1, 1), last), exposureScale);
    return float4(highlights * 0.25, 0.0);
}

float3 Blur(Texture2D<float4> source, float2 uv)
{
    uint width, height;
    source.GetDimensions(width, height);
    const float2 offset = 0.75 / float2(width, height);
    return 0.25 * (source.SampleLevel(LinearClamp, uv - offset, 0.0).rgb +
        source.SampleLevel(LinearClamp, uv + offset, 0.0).rgb +
        source.SampleLevel(LinearClamp, uv + float2(-offset.x, offset.y), 0.0).rgb +
        source.SampleLevel(LinearClamp, uv + float2(offset.x, -offset.y), 0.0).rgb);
}

float4 DownsamplePixel(float4 position : SV_Position) : SV_Target0
{
    return float4(Blur(Input, position.xy * Pass.InverseDestinationSize), 0.0);
}

float4 UpsamplePixel(float4 position : SV_Position) : SV_Target0
{
    const float3 fine = Input.Load(int3(int2(position.xy), 0)).rgb;
    const float3 coarse = Blur(Secondary, position.xy * Pass.InverseDestinationSize);
    return float4(lerp(fine, coarse, 0.65), 0.0);
}
