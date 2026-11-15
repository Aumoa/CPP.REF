// Row-vector convention matches Numerics. Both APIs receive the same 64 bytes.
struct DrawConstants
{
    row_major float4x4 LocalToClip;
};

#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<DrawConstants> Draw;
#else
ConstantBuffer<DrawConstants> Draw : register(b0);
#endif

struct VertexInput
{
    float3 Position : POSITION;
    float3 Color : COLOR0;
};

struct VertexOutput
{
    float4 Position : SV_Position;
    float3 Color : COLOR0;
};

VertexOutput VertexMain(VertexInput input)
{
    VertexOutput output;
    output.Position = mul(float4(input.Position, 1.0), Draw.LocalToClip);
    output.Color = input.Color;
    return output;
}

float4 PixelMain(VertexOutput input) : SV_Target0
{
    return float4(input.Color, 1.0);
}
