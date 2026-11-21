#include <metal_stdlib>
using namespace metal;

struct DrawConstants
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

vertex VertexOutput VertexMain(VertexInput input [[stage_in]], constant DrawConstants& draw [[buffer(1)]])
{
    const float4 position = float4(input.Position, 1.0);
    return
    {
        position.x * draw.Rows[0] + position.y * draw.Rows[1] + position.z * draw.Rows[2] + position.w * draw.Rows[3],
        input.Color,
    };
}

fragment float4 PixelMain(VertexOutput input [[stage_in]])
{
    return float4(input.Color, 1.0);
}
