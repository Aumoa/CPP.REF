#include "ShaderPlatform.hlsli"
#define LIBE_GRID_FRACT frac
#define LIBE_GRID_MIX lerp
#include "GroundGridLighting.inc"

struct GridConstants
{
    float4 Right;
    float4 Up;
    float4 Forward;
    float4 Eye;
};

LIBE_PUSH_CONSTANT(GridConstants, Grid, 0);

struct VertexOutput
{
    float4 Position : SV_Position;
    float3 Direction : TEXCOORD0;
    nointerpolation float3 Eye : TEXCOORD1;
};

VertexOutput VertexMain(uint vertexId : SV_VertexID)
{
    const float2 position = float2(vertexId == 1 ? 3.0 : -1.0, vertexId == 2 ? 3.0 : -1.0);
    VertexOutput output =
    {
        float4(position, 0.0, 1.0),
        Grid.Forward.xyz + position.x * Grid.Right.xyz + position.y * Grid.Up.xyz,
        Grid.Eye.xyz,
    };
    return output;
}

float4 PixelMain(VertexOutput input) : SV_Target0
{
    return ShadeGroundGrid(input.Direction, input.Eye);
}
