#include <metal_stdlib>
using namespace metal;

struct MeshConstants
{
    float4 Rows[4];
};

struct VertexInput
{
    float3 Position [[attribute(0)]];
    float3 Color [[attribute(1)]];
};

struct VertexOutput
{
    float4 Position [[position]];
    float3 Color;
};

vertex VertexOutput VertexMain(VertexInput input [[stage_in]], constant MeshConstants& mesh [[buffer(1)]])
{
    const float3 position = input.Position;
    return
    {
        position.x * mesh.Rows[0] + position.y * mesh.Rows[1] + position.z * mesh.Rows[2] + mesh.Rows[3],
        input.Color,
    };
}

fragment float4 PixelMain(VertexOutput input [[stage_in]])
{
    return float4(input.Color, 1.0);
}
