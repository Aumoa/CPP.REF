#include "ShaderPlatform.hlsli"

struct DrawConstants
{
    float2 Rotation;
    float2 Scale;
    float2 Center;
};

LIBE_PUSH_CONSTANT(DrawConstants, Draw, 0);

struct VertexOutput
{
    float4 Position : SV_Position;
    float3 Color : COLOR0;
};

VertexOutput VertexMain(uint vertexId : SV_VertexID)
{
    const float2 positions[3] =
    {
        float2(0.0, 0.84),
        float2(-0.72746, -0.42),
        float2(0.72746, -0.42),
    };
    const float3 colors[3] =
    {
        float3(1.0, 0.045, 0.16),
        float3(0.035, 1.0, 0.52),
        float3(0.13, 0.055, 1.0),
    };

    float2 p = positions[vertexId];
    float2 rotated = Draw.Rotation.x * p + Draw.Rotation.y * float2(-p.y, p.x);
    VertexOutput output;
    output.Position = float4(rotated * Draw.Scale + Draw.Center, 0.5, 1.0);
    output.Color = colors[vertexId];
    return output;
}

float4 PixelMain(VertexOutput input) : SV_Target0
{
    return float4(input.Color, 1.0);
}
