#include "ShaderPlatform.hlsli"

struct MeshConstants
{
    float4 Rows[4];
};

LIBE_PUSH_CONSTANT(MeshConstants, Mesh, 0);

struct VertexOutput
{
    float4 Position : SV_Position;
    float3 Color : COLOR;
};

VertexOutput VertexMain(float3 position : POSITION, float3 color : COLOR)
{
    VertexOutput output =
    {
        position.x * Mesh.Rows[0] + position.y * Mesh.Rows[1] + position.z * Mesh.Rows[2] + Mesh.Rows[3],
        color,
    };
    return output;
}

float4 PixelMain(VertexOutput input) : SV_Target
{
    return float4(input.Color, 1.0);
}
