#include "ShaderPlatform.hlsli"
#include "ExposureEncoding.hlsli"

struct ToneMapConstants
{
    float ExposureScale;
    float ShoulderEnabled;
    float ExposureSlot;
};

LIBE_PUSH_CONSTANT(ToneMapConstants, Pass, 0);
LIBE_BINDING(0, 0) Texture2D<float4> SceneColor : register(t0);
LIBE_BINDING(2, 0) Texture2D<float> Exposure : register(t1);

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
