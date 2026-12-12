#include "ShaderPlatform.hlsli"

struct DecalConstants
{
    float4 LocalToClip[4];
    float4 LocalToProjector[3];
    float4 Tint;
};

LIBE_PUSH_CONSTANT(DecalConstants, Decal, 0);
LIBE_BINDING(0, 0) Texture2D<float4> DecalTexture : register(t0);
LIBE_BINDING(1, 0) SamplerState DecalSampler : register(s0);
LIBE_BINDING(0, 1) Texture2D<float4> OpaqueGeometry : register(t1);

struct DecalVertexOutput
{
    float4 Position : SV_Position;
    float3 Projector : TEXCOORD0;
};

DecalVertexOutput VertexMain(float3 position : POSITION)
{
    const float4 local = float4(position, 1.0);
    // Match the opaque vertex transform so the same surface has the same device depth.
    const float4 clip = local.x * Decal.LocalToClip[0] + local.y * Decal.LocalToClip[1] +
        local.z * Decal.LocalToClip[2] + local.w * Decal.LocalToClip[3];
    const DecalVertexOutput output =
    {
        clip,
        float3(dot(local, Decal.LocalToProjector[0]), dot(local, Decal.LocalToProjector[1]),
            dot(local, Decal.LocalToProjector[2])),
    };
    return output;
}

float4 PixelMain(DecalVertexOutput input) : SV_Target0
{
    if (any(abs(input.Projector) > 1.0) ||
        OpaqueGeometry.Load(int3(int2(input.Position.xy), 0)).w != input.Position.z)
    {
        discard;
    }

    const float2 uv = input.Projector.xy * float2(0.5, -0.5) + 0.5;
    return DecalTexture.Sample(DecalSampler, uv) * float4(Decal.Tint.rgb, saturate(Decal.Tint.a));
}
