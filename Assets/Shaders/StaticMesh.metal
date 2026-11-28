#include <metal_stdlib>
using namespace metal;

struct MeshConstants
{
    float4 Rows[4];
    float4 Rotation;
    float4 InverseScale;
    float4 TowardLight;
    float4 Radiance;
};

struct DepthMapConstants
{
    float4 Rows[4];
};

float4 TransformPosition(float4 position, constant float4* rows)
{
    return position.x * rows[0] + position.y * rows[1] + position.z * rows[2] + position.w * rows[3];
}

struct DepthVertexInput
{
    float3 Position [[attribute(0)]];
};

vertex float4 DepthVertex(DepthVertexInput input [[stage_in]], constant MeshConstants& mesh [[buffer(1)]])
{
    return TransformPosition(float4(input.Position, 1.0), mesh.Rows);
}

struct VertexInput
{
    float3 Position [[attribute(0)]];
    float3 Color [[attribute(1)]];
    float3 Normal [[attribute(2)]];
};

struct VertexOutput
{
    float4 Position [[position]];
    float3 Color;
    float3 Normal;
    float4 ShadowPosition;
};

vertex VertexOutput VertexMain(VertexInput input [[stage_in]], constant MeshConstants& mesh [[buffer(1)]],
    constant DepthMapConstants& depthMap [[buffer(2)]])
{
    const float4 clip = TransformPosition(float4(input.Position, 1.0), mesh.Rows);
    const float3 scaledNormal = input.Normal * mesh.InverseScale.xyz;
    const float3 twiceCross = 2.0 * cross(mesh.Rotation.xyz, scaledNormal);
    return
    {
        clip,
        input.Color,
        scaledNormal + mesh.Rotation.w * twiceCross + cross(mesh.Rotation.xyz, twiceCross),
        TransformPosition(clip, depthMap.Rows),
    };
}

using ShadowMapTexture = depth2d<float, access::read>;

float ReadShadowDepth(ShadowMapTexture map, int2 texel)
{
    return map.read(uint2(texel));
}

#include "ShadowFiltering.inc"

fragment float4 PixelMain(VertexOutput input [[stage_in]], constant MeshConstants& mesh [[buffer(1)]],
    ShadowMapTexture shadowDepth [[texture(0)]])
{
    const float lengthSquared = dot(input.Normal, input.Normal);
    const float diffuse = lengthSquared > 0.0
        ? saturate(dot(input.Normal, mesh.TowardLight.xyz) * rsqrt(lengthSquared))
        : 0.0;
    const float3 shadowCoordinate = GetShadowCoordinate(input.ShadowPosition);
    const float2 depthGradient = GetReceiverDepthGradient(dfdx(shadowCoordinate), dfdy(shadowCoordinate));
    float visibility = 1.0;
    if (diffuse > 0.0 && any(mesh.Radiance.xyz > 0.0))
    {
        const int2 dimensions = int2(shadowDepth.get_width(), shadowDepth.get_height());
        const float2 spread = float2(mesh.InverseScale.w, mesh.TowardLight.w);
        visibility = ShadowVisibility(shadowDepth, dimensions, shadowCoordinate, depthGradient, spread, diffuse);
    }
    return float4(input.Color * (0.25 + diffuse * visibility * mesh.Radiance.xyz), 1.0);
}
