#include "ShaderPlatform.hlsli"
#define LIBE_SKY_MIX lerp
#include "SkyLighting.inc"

struct SkyConstants
{
    float4 Right;
    float4 Up;
    float4 Forward;
    float4 TowardSun;
    float4 SunRadiance;
};

LIBE_PUSH_CONSTANT(SkyConstants, Sky, 0);

struct VertexOutput
{
    float4 Position : SV_Position;
    float3 Direction : TEXCOORD0;
};

VertexOutput VertexMain(uint vertexId : SV_VertexID)
{
    const float2 position = float2(vertexId == 1 ? 3.0 : -1.0, vertexId == 2 ? 3.0 : -1.0);
    VertexOutput output =
    {
        float4(position, 0.0, 1.0),
        Sky.Forward.xyz + position.x * Sky.Right.xyz + position.y * Sky.Up.xyz,
    };
    return output;
}

float4 PixelMain(VertexOutput input) : SV_Target0
{
    return float4(GetSkyRadiance(input.Direction, Sky.TowardSun.xyz, Sky.SunRadiance.xyz), 1.0);
}
