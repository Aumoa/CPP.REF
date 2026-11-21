#include <metal_stdlib>

using namespace metal;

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

struct DrawConstants
{
    float4 Rows[4];
};

vertex VertexOutput VertexMain(VertexInput input [[stage_in]], constant DrawConstants& draw [[buffer(1)]])
{
    const float4 position = float4(input.Position, 1.0f);
    return VertexOutput
    {
        position.x * draw.Rows[0] + position.y * draw.Rows[1] +
            position.z * draw.Rows[2] + position.w * draw.Rows[3],
        input.Color,
    };
}

fragment float4 PixelMain(VertexOutput input [[stage_in]])
{
    return float4(input.Color, 1.0f);
}

// Exercise bufferless pipelines, firstVertex, and alpha blending independently of the RGB triangle.
vertex VertexOutput ProceduralMain(uint index [[vertex_id]])
{
    const float2 positions[]
    {
        float2(-1, -1),
        float2(3, -1),
        float2(-1, 3),
    };
    return VertexOutput
    {
        float4(positions[index - 3], 0, 1),
        float3(1, 0, 0),
    };
}

fragment float4 BlendMain(VertexOutput input [[stage_in]])
{
    return float4(input.Color, 0.5f);
}

struct ImageOutput
{
    float4 Position [[position]];
    float2 Uv;
};

vertex ImageOutput ImageMain(uint index [[vertex_id]])
{
    const float2 positions[]
    {
        float2(-1, -1),
        float2(3, -1),
        float2(-1, 3),
    };
    const float2 position = positions[index - 3];
    return
    {
        float4(position, 0, 1),
        float2((position.x + 1) / 2, (1 - position.y) / 2),
    };
}

fragment float4 ImagePixelMain(ImageOutput input [[stage_in]], texture2d<float> image [[texture(0)]],
    sampler imageSampler [[sampler(0)]])
{
    return image.sample(imageSampler, input.Uv);
}
