struct DrawConstants
{
    float4 Bounds;
    float4 Color;
};

#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<DrawConstants> Draw;
#else
ConstantBuffer<DrawConstants> Draw : register(b0);
#endif

struct VertexOutput
{
    float4 Position : SV_Position;
    float4 Color : COLOR0;
};

VertexOutput VertexMain(uint vertexId : SV_VertexID)
{
    const uint corners[6] =
    {
        0, 1, 2, 2, 1, 3,
    };
    uint corner = corners[vertexId];
    VertexOutput output;
    output.Position = float4((corner & 1) != 0 ? Draw.Bounds.z : Draw.Bounds.x,
        (corner & 2) != 0 ? Draw.Bounds.w : Draw.Bounds.y, 0.0, 1.0);
    output.Color = Draw.Color;
    return output;
}

float4 PixelMain(VertexOutput input) : SV_Target0
{
    return input.Color;
}
