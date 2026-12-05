#include "SurfaceTypes.hlsli"

// X/Y each carry 16 normal bits. Lit uses the upper bytes for reflectance,
// while Toon uses negative Y with a one-based bias and a face bit above the normal.
static const float kUnlitSurface = -1.0;
static const float kDegenerateSurface = -2.0;
static const uint kToonFaceBit = 1u << 16;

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

float2 DecodeReflectance(uint packed)
{
    return float2(packed & 255u, (packed >> 8) & 255u) / 255.0;
}

float2 UnpackReflectance(float2 encoded)
{
    if (encoded.y < 0.0)
    {
        return float2(1.0, 0.0);
    }
    return float2(uint2(max(encoded, 0.0)) >> 16) / 255.0;
}

float4 PackSurface(float3 normal, float3 color, float depth, float2 reflectance, bool selected,
    uint shadingModel = kSurfaceLit, uint faceShadowGroup = 0u)
{
    const float sum = abs(normal.x) + abs(normal.y) + abs(normal.z);
    const float3 n = normal / max(sum, 1e-20);
    const float2 oct = n.z < 0.0 ? (1.0 - abs(n.yx)) * OctSign(n.xy) : n.xy;
    const uint2 encodedNormal = uint2(round(saturate(oct * 0.5 + 0.5) * 65535.0));
    const uint2 encodedReflectance = uint2(round(saturate(reflectance) * 255.0));
    float2 encoded = sum > 0.0 ? float2(encodedNormal | (encodedReflectance << 16)) : float2(kDegenerateSurface, 0.0);
    if (shadingModel == kSurfaceToon || shadingModel == kSurfaceToonFace)
    {
        const uint face = shadingModel == kSurfaceToonFace ? kToonFaceBit : 0u;
        encoded.y = -float(((uint(encoded.y) & 65535u) | face) + 1u);
    }
    if (shadingModel == kSurfaceToonFace)
    {
        // The upper bytes are unused for Toon reflectance. Both packed values are exactly representable.
        if (sum > 0.0)
        {
            encoded.x = float(encodedNormal.x | ((faceShadowGroup & 255u) << 16));
        }
        encoded.y -= float((faceShadowGroup >> 8) << 17);
    }
    return float4(encoded, PackAlbedo(color, selected), depth);
}

float4 PackUnlitSurface(float3 color, float depth, bool selected)
{
    return float4(kUnlitSurface, 0.0, PackAlbedo(color, selected), depth);
}

bool IsUnlitSurface(float4 surface)
{
    return surface.x == kUnlitSurface;
}

bool IsToonSurface(float4 surface)
{
    return surface.y < 0.0;
}

bool IsToonFaceSurface(float4 surface)
{
    return surface.y < -float(kToonFaceBit);
}

uint FaceShadowGroup(float4 surface)
{
    if (!IsToonFaceSurface(surface) || surface.x < 0.0)
    {
        return 0u;
    }
    return (uint(surface.x) >> 16) | ((uint(-surface.y - 1.0) >> 17) << 8);
}

float3 UnpackNormal(float2 encoded)
{
    if (encoded.x < 0.0)
    {
        return float3(0.0, 0.0, 0.0);
    }
    encoded.y = encoded.y < 0.0 ? -encoded.y - 1.0 : encoded.y;
    const float2 oct = float2(uint2(encoded) & 65535u) * (2.0 / 65535.0) - 1.0;
    const float z = 1.0 - abs(oct.x) - abs(oct.y);
    const float2 xy = z < 0.0 ? (1.0 - abs(oct.yx)) * OctSign(oct) : oct;
    return normalize(float3(xy, z));
}

float3 UnpackAlbedo(float packed)
{
    const uint rgb = uint(packed < 0.0 ? -packed - 1.0 : packed);
    return float3(rgb & 255u, (rgb >> 8) & 255u, (rgb >> 16) & 255u) / 255.0;
}
