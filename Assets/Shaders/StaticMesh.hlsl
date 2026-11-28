#include "ShaderPlatform.hlsli"

struct MeshConstants
{
    float4 Rows[4];
    float4 Rotation;
    float4 InverseScale;
    float4 TowardLight;
    float4 Radiance;
};

LIBE_PUSH_CONSTANT(MeshConstants, Mesh, 0);

struct DepthMapConstants
{
    float4 Rows[4];
};

LIBE_BINDING(2, 0) ConstantBuffer<DepthMapConstants> DepthMap : register(b1);
LIBE_BINDING(0, 0) Texture2D<float> ShadowDepth : register(t0);

float4 TransformPosition(float4 position, float4 rows[4])
{
    return position.x * rows[0] + position.y * rows[1] + position.z * rows[2] + position.w * rows[3];
}

float4 DepthVertex(float3 position : POSITION) : SV_Position
{
    return TransformPosition(float4(position, 1.0), Mesh.Rows);
}

struct VertexOutput
{
    float4 Position : SV_Position;
    float3 Color : COLOR;
    float3 Normal : NORMAL;
    float4 ShadowPosition : TEXCOORD0;
};

VertexOutput VertexMain(float3 position : POSITION, float3 color : COLOR, float3 normal : NORMAL)
{
    const float3 scaledNormal = normal * Mesh.InverseScale.xyz;
    const float3 twiceCross = 2.0 * cross(Mesh.Rotation.xyz, scaledNormal);
    const float4 clip = TransformPosition(float4(position, 1.0), Mesh.Rows);
    VertexOutput output =
    {
        clip,
        color,
        scaledNormal + Mesh.Rotation.w * twiceCross + cross(Mesh.Rotation.xyz, twiceCross),
        TransformPosition(clip, DepthMap.Rows),
    };
    return output;
}

typedef Texture2D<float> ShadowMapTexture;

float ReadShadowDepth(ShadowMapTexture map, int2 texel)
{
    return map.Load(int3(texel, 0));
}

#include "ShadowFiltering.inc"

float4 PixelMain(VertexOutput input) : SV_Target
{
    const float lengthSquared = dot(input.Normal, input.Normal);
    const float diffuse = lengthSquared > 0.0
        ? saturate(dot(input.Normal, Mesh.TowardLight.xyz) * rsqrt(lengthSquared))
        : 0.0;
    const float3 shadowCoordinate = GetShadowCoordinate(input.ShadowPosition);
    const float2 depthGradient = GetReceiverDepthGradient(ddx(shadowCoordinate), ddy(shadowCoordinate));
    float visibility = 1.0;
    if (diffuse > 0.0 && any(Mesh.Radiance.xyz > 0.0))
    {
        uint width;
        uint height;
        ShadowDepth.GetDimensions(width, height);
        const float2 spread = float2(Mesh.InverseScale.w, Mesh.TowardLight.w);
        visibility = ShadowVisibility(ShadowDepth, int2(width, height), shadowCoordinate, depthGradient, spread, diffuse);
    }
    return float4(input.Color * (0.25 + diffuse * visibility * Mesh.Radiance.xyz), 1.0);
}
