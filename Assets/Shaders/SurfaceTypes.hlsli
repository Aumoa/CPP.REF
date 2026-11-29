#pragma once

struct VertexOutput
{
    float4 Position : SV_Position;
    float3 Color : COLOR;
    float3 Normal : NORMAL;
};

struct SurfaceInput
{
    float3 WorldNormal;
};

struct SurfaceOutput
{
    float3 BaseColor;
    float3 WorldNormal;
};
