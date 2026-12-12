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
    uint ReflectionsEnabled;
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

struct SurfaceOutput
{
    float3 BaseColor;
    float3 WorldNormal;
};

float3 NormalizeSurfaceNormal(float3 normal)
{
    return normal * rsqrt(max(dot(normal, normal), 1e-20));
}
