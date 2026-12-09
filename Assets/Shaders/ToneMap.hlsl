#include "ShaderPlatform.hlsli"
#include "ExposureEncoding.hlsli"

struct ToneMapConstants
{
    float ExposureScale;
    float ShoulderEnabled;
    float ExposureSlot;
    float FlareSlot;
    float2 ViewCenter;
    float InverseViewHeight;
    float Padding;
    float2 SunCenter;
    float2 InverseBloomCoverage;
    float2 BloomViewportOrigin;
    float BloomIntensity;
};

LIBE_PUSH_CONSTANT(ToneMapConstants, Pass, 0);
LIBE_BINDING(0, 0) Texture2D<float4> SceneColor : register(t0);
LIBE_BINDING(1, 0) SamplerState LinearClamp : register(s0);
LIBE_BINDING(2, 0) Texture2D<float> Exposure : register(t1);
LIBE_BINDING(3, 0) Texture2D<float4> Flare : register(t2);
LIBE_BINDING(4, 0) Texture2D<float4> Bloom : register(t3);

float4 VertexMain(uint vertexId : SV_VertexID) : SV_Position
{
    const float2 position = float2(vertexId == 1 ? 3.0 : -1.0, vertexId == 2 ? 3.0 : -1.0);
    return float4(position, 0.0, 1.0);
}

float4 ToneMap(float4 scene, float exposureScale)
{
    const float3 exposed = max(scene.rgb, 0.0) * exposureScale;
    const float peak = max(exposed.r, max(exposed.g, exposed.b));

    // Identity below the shoulder, continuous slope at the knee, and an asymptote at white.
    // Scale all channels together so a bright highlight keeps its hue.
    const float knee = 0.65;
    const float excess = max(peak - knee, 0.0);
    const float mappedPeak = knee + (1.0 - knee) * (excess / (excess + 1.0 - knee));
    const float scale = min(1.0, mappedPeak / max(peak, knee));
    return float4(saturate(exposed * lerp(1.0, scale, Pass.ShoulderEnabled)), scene.a);
}

float4 PixelMain(float4 position : SV_Position) : SV_Target0
{
    return ToneMap(SceneColor.Load(int3(int2(position.xy), 0)), Pass.ExposureScale);
}

float4 AutomaticPixel(float4 position : SV_Position) : SV_Target0
{
    const float encoded = Exposure.Load(int3(int(Pass.ExposureSlot), 0, 0));
    return ToneMap(SceneColor.Load(int3(int2(position.xy), 0)), exp2(encoded - kExposureEncodingOffset));
}

float SoftDisk(float2 offset, float inner, float outer)
{
    return 1.0 - smoothstep(inner * inner, outer * outer, dot(offset, offset));
}

float3 GetLensFlare(float2 pixel)
{
    const float3 light = Flare.Load(int3(int(Pass.FlareSlot), 0, 0)).rgb;
    if (all(light == 0.0))
    {
        return 0.0;
    }

    const float2 fromCenter = (pixel - Pass.ViewCenter) * Pass.InverseViewHeight;
    const float2 axis = (Pass.SunCenter - Pass.ViewCenter) * Pass.InverseViewHeight;
    const float halo = SoftDisk(fromCenter - axis, 0.015, 0.13);
    const float ghost = SoftDisk(fromCenter - 0.40 * axis, 0.006, 0.027);
    const float2 ringOffset = fromCenter + 0.90 * axis;
    const float ring = SoftDisk(ringOffset, 0.043, 0.058) - SoftDisk(ringOffset, 0.028, 0.043);
    const float stray = SoftDisk(fromCenter + 0.46 * axis, 0.008, 0.036);
    return light * (0.19 * halo + 0.09 * ghost * float3(0.90, 1.0, 1.35) +
        0.07 * ring * float3(0.75, 1.0, 1.60) + 0.05 * stray);
}

float4 LensFlarePixel(float4 position : SV_Position) : SV_Target0
{
    float4 scene = SceneColor.Load(int3(int2(position.xy), 0));
    scene.rgb += GetLensFlare(position.xy);
    const float exposureScale = Pass.ExposureScale > 0.0 ? Pass.ExposureScale :
        exp2(Exposure.Load(int3(int(Pass.ExposureSlot), 0, 0)) - kExposureEncodingOffset);
    return ToneMap(scene, exposureScale);
}

float4 BloomPixel(float4 position : SV_Position) : SV_Target0
{
    float4 scene = SceneColor.Load(int3(int2(position.xy), 0));
    const float2 bloomUv = (position.xy - Pass.BloomViewportOrigin) * Pass.InverseBloomCoverage;
    scene.rgb += Pass.BloomIntensity * Bloom.SampleLevel(LinearClamp, bloomUv, 0.0).rgb;
    if (Pass.FlareSlot >= 0.0)
    {
        scene.rgb += GetLensFlare(position.xy);
    }
    const float exposureScale = Pass.ExposureScale > 0.0 ? Pass.ExposureScale :
        exp2(Exposure.Load(int3(int(Pass.ExposureSlot), 0, 0)) - kExposureEncodingOffset);
    return ToneMap(scene, exposureScale);
}
