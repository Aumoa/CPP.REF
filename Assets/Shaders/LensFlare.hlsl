#include "ShaderPlatform.hlsli"
#include "SkySun.hlsli"

struct LensFlareConstants
{
    float4 Viewport;
    float4 SunProjection;
    float4 SunRadianceAndHeight;
    float Intensity;
};

LIBE_PUSH_CONSTANT(LensFlareConstants, Pass, 0);
LIBE_BINDING(0, 1) Texture2D<float4> Geometry : register(t1);

float ReadSkyCoverage(int2 pixel, int2 first, int2 last)
{
    if (any(pixel < first) || any(pixel > last))
    {
        return 0.0;
    }
    // The G-buffer clears its device depth channel to -1 where opaque geometry is absent.
    return Geometry.Load(int3(pixel, 0)).w < 0.0 ? 1.0 : 0.0;
}

float SampleSkyCoverage(float2 position, int2 first, int2 last)
{
    const float2 sample = position - 0.5;
    const int2 pixel = int2(floor(sample));
    const float2 fraction = frac(sample);
    const float top = lerp(ReadSkyCoverage(pixel, first, last),
        ReadSkyCoverage(pixel + int2(1, 0), first, last), fraction.x);
    const float bottom = lerp(ReadSkyCoverage(pixel + int2(0, 1), first, last),
        ReadSkyCoverage(pixel + int2(1, 1), first, last), fraction.x);
    return lerp(top, bottom, fraction.y);
}

float4 VisibilityPixel() : SV_Target0
{
    const float sunHeight = Pass.SunRadianceAndHeight.w;
    const float intensity = Pass.Intensity * GetSkySunVisibility(sunHeight);
    if (intensity <= 0.0)
    {
        return 0.0;
    }

    const int2 first = int2(Pass.Viewport.xy);
    const int2 last = first + int2(Pass.Viewport.zw) - 1;
    const float diskTangent = sqrt(1.0 / (kSunDiskEdgeCosine * kSunDiskEdgeCosine) - 1.0);
    const float2 radius = Pass.SunProjection.zw * diskTangent;
    const float2 taps[12] =
    {
        float2(-0.25, -0.75), float2(0.25, -0.75),
        float2(-0.75, -0.25), float2(-0.25, -0.25), float2(0.25, -0.25), float2(0.75, -0.25),
        float2(-0.75, 0.25), float2(-0.25, 0.25), float2(0.25, 0.25), float2(0.75, 0.25),
        float2(-0.25, 0.75), float2(0.25, 0.75),
    };
    float visibility = 0.0;
    [unroll]
    for (int index = 0; index < 12; ++index)
    {
        visibility += SampleSkyCoverage(Pass.SunProjection.xy + radius * taps[index], first, last);
    }
    const float3 color = GetSkySunColor(Pass.SunRadianceAndHeight.rgb, GetSkyDaylight(sunHeight));
    return float4(color * (intensity * visibility / 12.0), 0.0);
}
