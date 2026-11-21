#include <metal_stdlib>
using namespace metal;

struct DrawConstants
{
    float4 Bounds;
    float4 Color;
};

struct VertexOutput
{
    float4 Position [[position]];
    float4 Color;
};

vertex VertexOutput VertexMain(uint vertexId [[vertex_id]], constant DrawConstants& draw [[buffer(1)]])
{
    const uint corners[6] =
    {
        0, 1, 2, 2, 1, 3,
    };
    const uint corner = corners[vertexId];
    return
    {
        float4((corner & 1) != 0 ? draw.Bounds.z : draw.Bounds.x,
            (corner & 2) != 0 ? draw.Bounds.w : draw.Bounds.y, 0.0, 1.0),
        draw.Color,
    };
}

fragment float4 PixelMain(VertexOutput input [[stage_in]])
{
    return input.Color;
}
