#include <metal_stdlib>
using namespace metal;
#define LIBE_GRID_FRACT fract
#define LIBE_GRID_MIX mix
#include "GroundGridLighting.inc"

struct GridConstants
{
    float4 Right;
    float4 Up;
    float4 Forward;
    float4 Eye;
};

struct VertexOutput
{
    float4 Position [[position]];
    float3 Direction;
    float3 Eye [[flat]];
};

vertex VertexOutput VertexMain(uint vertexId [[vertex_id]], constant GridConstants& grid [[buffer(1)]])
{
    const float2 position = float2(vertexId == 1 ? 3.0 : -1.0, vertexId == 2 ? 3.0 : -1.0);
    return
    {
        float4(position, 0.0, 1.0),
        grid.Forward.xyz + position.x * grid.Right.xyz + position.y * grid.Up.xyz,
        grid.Eye.xyz,
    };
}

fragment float4 PixelMain(VertexOutput input [[stage_in]])
{
    return ShadeGroundGrid(input.Direction, input.Eye);
}
