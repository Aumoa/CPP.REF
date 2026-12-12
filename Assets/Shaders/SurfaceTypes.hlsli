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
};

struct SurfaceOutput
{
    float3 BaseColor;
    float3 WorldNormal;
};

float3 NormalizeSurfaceNormal(float3 normal)
{
    return normal * rsqrt(max(dot(normal, normal), 1e-20));
}
