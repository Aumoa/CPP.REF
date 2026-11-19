struct DrawConstants
{
    float4 Bounds;
    float4 Color;
    float4 UvBounds;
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
    float2 Uv : TEXCOORD0;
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
    output.Uv = float2((corner & 1) != 0 ? Draw.UvBounds.z : Draw.UvBounds.x,
        (corner & 2) != 0 ? Draw.UvBounds.w : Draw.UvBounds.y);
    return output;
}

#ifdef __spirv__
[[vk::binding(0, 0)]] Texture2D ImageTexture;
[[vk::binding(1, 0)]] SamplerState ImageSampler;
#else
Texture2D ImageTexture : register(t0);
SamplerState ImageSampler : register(s0);
#endif

float4 PixelMain(VertexOutput input) : SV_Target0
{
    return ImageTexture.Sample(ImageSampler, input.Uv) * input.Color;
}
