#pragma once

static const uint kSurfaceLit = 0u;
static const uint kSurfaceUnlit = 1u;
static const uint kSurfaceToon = 2u;
static const uint kSurfaceToonFace = 3u;

struct VertexOutput
{
    float4 Position : SV_Position;
    float2 Uv : TEXCOORD0;
    float3 Normal : NORMAL;
};

struct SurfaceInput
{
    float3 WorldNormal;
    float2 Uv;
    float2 ScreenUv;
    float SurfaceDepth;
    float4 SceneViewport;
    float3 DepthProjection;
    float3 SceneRight;
    float3 SceneUp;
    float3 LightDirection;
    float3 LightRadiance;
    uint ReflectionsEnabled;
    // Populated only for ray-traced camera hits. Zero encodes no source instance.
    uint RaySource;
    uint RayPrimitive;
};

struct SecondarySurfaceInput
{
    float3 WorldPosition;
    float3 WorldNormal;
    float3 RayDirection;
    float2 Uv;
};

SurfaceInput MakeSurfaceInput(float3 normal, float2 uv)
{
    SurfaceInput result = (SurfaceInput)0;
    result.WorldNormal = normal;
    result.Uv = uv;
    return result;
}

float LinearSurfaceDepth(float z, float3 projection)
{
    return projection.z != 0.0 ? projection.y / (z - projection.x) : (z - projection.y) / projection.x;
}

void SetSceneCoordinates(inout SurfaceInput surfaceInput, float4 position, float3 right, float4 up, float4 projectionRow)
{
    const uint2 packed = asuint(projectionRow.xy);
    const float4 viewport = float4(packed & 32767u, packed >> 15u);
    const float3 projection = float3(projectionRow.zw, abs(up.w) - 3.0);
    surfaceInput.SceneRight = right;
    surfaceInput.SceneUp = up.xyz;
    surfaceInput.ReflectionsEnabled = uint(up.w > 0.0);
    surfaceInput.SceneViewport = viewport;
    surfaceInput.DepthProjection = projection;
    surfaceInput.ScreenUv = (position.xy - viewport.xy) / viewport.zw;
    surfaceInput.SurfaceDepth = LinearSurfaceDepth(position.z, projection);
}

struct SurfaceOutput
{
    float3 BaseColor;
    float3 WorldNormal;
};

float3 NormalizeSurfaceNormal(float3 normal)
{
    return normal * rsqrt(max(dot(normal, normal), 1e-20));
}
