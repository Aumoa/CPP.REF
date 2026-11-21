#include <metal_stdlib>
using namespace metal;

struct DrawConstants
{
    float4 Bounds;
    float4 Color;
    float4 UvBounds;
};

struct VertexOutput
{
    float4 Position [[position]];
    float4 Color;
    float2 Uv;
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
        float2((corner & 1) != 0 ? draw.UvBounds.z : draw.UvBounds.x,
            (corner & 2) != 0 ? draw.UvBounds.w : draw.UvBounds.y),
    };
}

fragment float4 PixelMain(VertexOutput input [[stage_in]], texture2d<float> image [[texture(0)]],
    sampler imageSampler [[sampler(0)]])
{
    return image.sample(imageSampler, input.Uv) * input.Color;
}
