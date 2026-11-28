#include <metal_stdlib>
using namespace metal;
#define LIBE_SKY_MIX mix
#include "SkyLighting.inc"

struct SkyConstants
{
    float4 Right;
    float4 Up;
    float4 Forward;
    float4 TowardSun;
    float4 SunRadiance;
};

struct VertexOutput
{
    float4 Position [[position]];
    float3 Direction;
};

vertex VertexOutput VertexMain(uint vertexId [[vertex_id]], constant SkyConstants& sky [[buffer(1)]])
{
    const float2 position = float2(vertexId == 1 ? 3.0 : -1.0, vertexId == 2 ? 3.0 : -1.0);
    return
    {
        float4(position, 0.0, 1.0),
        sky.Forward.xyz + position.x * sky.Right.xyz + position.y * sky.Up.xyz,
    };
}

fragment float4 PixelMain(VertexOutput input [[stage_in]], constant SkyConstants& sky [[buffer(1)]])
{
    return float4(GetSkyRadiance(input.Direction, sky.TowardSun.xyz, sky.SunRadiance.xyz), 1.0);
}
