#pragma once
#include "SurfaceTypes.hlsli"
#if LIBE_WITH_TOON_RENDERING
#include "Toon/GBuffer.inc"

#else
bool IsToonSurface(float4 surface)
{
    return false;
}

bool IsToonFaceSurface(float4 surface)
{
    return false;
}

uint FaceShadowGroup(float4 surface)
{
    return 0u;
}
#endif

// X/Y each carry 16 normal bits. Lit uses the upper bytes for reflectance.
static const float kUnlitSurface = -1.0;
static const float kDegenerateSurface = -2.0;

float2 OctSign(float2 value)
{
    return float2(value.x < 0.0 ? -1.0 : 1.0, value.y < 0.0 ? -1.0 : 1.0);
}

bool IsSelectedMesh(uint drawFlags)
{
    return (drawFlags & (1u << 16)) != 0;
}

float PackAlbedo(float3 color, bool selected)
{
    const uint3 rgb = uint3(round(saturate(color) * 255.0));
    const uint packed = rgb.x | (rgb.y << 8) | (rgb.z << 16);
    // The bias preserves the selection bit for black. All 24 RGB bits remain exact.
    return selected ? -float(packed + 1u) : float(packed);
}

// A finite tagged float outside the numeric RGB range. Keep the sign for selection.
static const uint kCameraOnlyAlbedoTag = 0x50000000u;

float4 ApplyCameraOnlyFlag(float4 surface, float drawFlags)
{
    if ((asuint(drawFlags) & 0x80000000u) != 0u)
    {
        const uint rgb = uint(surface.z < 0.0 ? -surface.z - 1.0 : surface.z);
        surface.z = asfloat(kCameraOnlyAlbedoTag | rgb | (asuint(surface.z) & 0x80000000u));
    }
    return surface;
}

bool IsCameraOnlySurface(float4 surface)
{
    return abs(surface.z) >= asfloat(kCameraOnlyAlbedoTag);
}

float2 DecodeReflectance(uint packed)
{
    return float2(packed & 255u, (packed >> 8) & 255u) / 255.0;
}

float2 UnpackReflectance(float2 encoded)
{
#if LIBE_WITH_TOON_RENDERING
    if (encoded.y < 0.0)
    {
        return float2(1.0, 0.0);
    }
#endif
    return float2(uint2(max(encoded, 0.0)) >> 16) / 255.0;
}

float4 PackSurface(float3 normal, float3 color, float depth, float2 reflectance, bool selected,
    uint shadingModel = kSurfaceLit, uint outlineSizeDeficit = 0u, uint faceShadowGroup = 0u,
    bool occludesToonFace = false, float toonShadowStrength = -1.0, float toonLightFeather = 0.0)
{
    const float sum = abs(normal.x) + abs(normal.y) + abs(normal.z);
    const float3 n = normal / max(sum, 1e-20);
    const float2 oct = n.z < 0.0 ? (1.0 - abs(n.yx)) * OctSign(n.xy) : n.xy;
    const uint2 encodedNormal = uint2(round(saturate(oct * 0.5 + 0.5) * 65535.0));
    const uint2 encodedReflectance = uint2(round(saturate(reflectance) * 255.0));
    float2 encoded = sum > 0.0 ? float2(encodedNormal | (encodedReflectance << 16)) : float2(kDegenerateSurface, 0.0);
#if LIBE_WITH_TOON_RENDERING
    if (shadingModel == kSurfaceToon || shadingModel == kSurfaceToonFace)
    {
        encoded = PackToonSurfaceNormal(encodedNormal, sum > 0.0, shadingModel, outlineSizeDeficit,
            faceShadowGroup, occludesToonFace, toonShadowStrength, toonLightFeather);
    }
#endif
    return float4(encoded, PackAlbedo(color, selected), depth);
}

float4 PackUnlitSurface(float3 color, float depth, bool selected)
{
    return float4(kUnlitSurface, 0.0, PackAlbedo(color, selected), depth);
}

bool IsUnlitSurface(float4 surface)
{
    return surface.y == 0.0 && surface.x == kUnlitSurface;
}

float3 UnpackNormal(float2 encoded)
{
#if LIBE_WITH_TOON_RENDERING
    const bool toon = encoded.y < 0.0;
    if (toon ? encoded.x == 0.0 : encoded.x < 0.0)
    {
        return float3(0.0, 0.0, 0.0);
    }
    const uint x = toon ? UnpackToonNormal(encoded.x) : uint(encoded.x);
    const uint y = uint(encoded.y < 0.0 ? -encoded.y - 1.0 : encoded.y);
#else
    if (encoded.x < 0.0)
    {
        return float3(0.0, 0.0, 0.0);
    }
    const uint x = uint(encoded.x);
    const uint y = uint(encoded.y);
#endif
    const float2 oct = float2(uint2(x, y) & 65535u) * (2.0 / 65535.0) - 1.0;
    const float z = 1.0 - abs(oct.x) - abs(oct.y);
    const float2 xy = z < 0.0 ? (1.0 - abs(oct.yx)) * OctSign(oct) : oct;
    return normalize(float3(xy, z));
}

float3 UnpackAlbedo(float packed)
{
    const uint rgb = abs(packed) >= asfloat(kCameraOnlyAlbedoTag) ? asuint(packed) & 0xFFFFFFu :
        uint(packed < 0.0 ? -packed - 1.0 : packed);
    return float3(rgb & 255u, (rgb >> 8) & 255u, (rgb >> 16) & 255u) / 255.0;
}
