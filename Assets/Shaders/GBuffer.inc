#include "SurfaceTypes.hlsli"

// X/Y each carry 16 normal bits. Lit uses the upper bytes for reflectance,
// Toon Y stores the normal, face bit and outline size with a negative one-based bias.
// Ordinary Toon X stores the normal, face occluder bit, shadow strength and light feather.
// ToonFace X also stores its face shadow group.
static const float kUnlitSurface = -1.0;
static const float kDegenerateSurface = -2.0;
static const uint kToonFaceBit = 1u << 16;
static const uint kToonFaceOccluderBit = 1u << 16;
static const uint kToonShadowStrengthShift = 17;
static const uint kToonShadowStrengthSteps = 126u;
static const uint kToonLightFeatherShift = 24;
static const uint kToonLightFeatherSteps = 127u;
static const uint kOutlineSizeDeficitShift = 17;
static const uint kOutlineSizeDeficitMask = 127u;
static const uint kFaceShadowGroupMask = 32767u;
static const uint kToonNormalFloatBase = 0x00800000u;
static const uint kToonNormalMagnitudeMask = 0x3fffffffu;

bool HasToonFaceEncoding(float encodedY)
{
    return (uint(max(-encodedY - 1.0, 0.0)) & kToonFaceBit) != 0u;
}

float PackToonNormal(uint payload)
{
    // Store 31 bits in a finite, normal float. Zero remains reserved for a missing normal.
    const uint magnitude = (payload & kToonNormalMagnitudeMask) + kToonNormalFloatBase;
    return asfloat(magnitude | ((payload & 0x40000000u) << 1));
}

uint UnpackToonNormal(float encoded)
{
    const uint bits = asuint(encoded);
    return ((bits & 0x7fffffffu) - kToonNormalFloatBase) | ((bits >> 31) << 30);
}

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
    uint shadingModel = kSurfaceLit, uint outlineSizeDeficit = 0u, uint faceShadowGroup = 0u,
    bool occludesToonFace = false, float toonShadowStrength = -1.0, float toonLightFeather = 0.0)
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
        const uint outline = outlineSizeDeficit << kOutlineSizeDeficitShift;
        encoded.y = -float(((uint(encoded.y) & 65535u) | face | outline) + 1u);
    }
    if (shadingModel == kSurfaceToonFace)
    {
        encoded.x = sum > 0.0 ? PackToonNormal(encodedNormal.x | (faceShadowGroup << 16)) : 0.0;
    }
    else if (shadingModel == kSurfaceToon)
    {
        const uint occluder = occludesToonFace ? kToonFaceOccluderBit : 0u;
        // Reserve zero for the legacy ramp; the other codes represent [0, 1].
        const uint shadow = toonShadowStrength < 0.0 ? 0u :
            uint(round(saturate(toonShadowStrength) * kToonShadowStrengthSteps)) + 1u;
        const uint feather = uint(round(saturate(toonLightFeather) * kToonLightFeatherSteps));
        encoded.x = sum > 0.0 ? PackToonNormal(encodedNormal.x | occluder |
            (shadow << kToonShadowStrengthShift) | (feather << kToonLightFeatherShift)) : 0.0;
    }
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

bool IsToonSurface(float4 surface)
{
    return surface.y < 0.0;
}

bool IsToonFaceSurface(float4 surface)
{
    return HasToonFaceEncoding(surface.y);
}

bool IsToonFaceOccluder(float4 surface)
{
    return IsToonSurface(surface) && !IsToonFaceSurface(surface) && surface.x != 0.0 &&
        (UnpackToonNormal(surface.x) & kToonFaceOccluderBit) != 0u;
}

float2 ToonLightingParameters(float4 surface)
{
    const uint payload = surface.x != 0.0 ? UnpackToonNormal(surface.x) : 0u;
    const uint shadow = (payload >> kToonShadowStrengthShift) & 127u;
    const uint feather = payload >> kToonLightFeatherShift;
    return float2(shadow == 0u ? -1.0 : float(shadow - 1u) / float(kToonShadowStrengthSteps),
        float(feather) / float(kToonLightFeatherSteps));
}

float ToonOutlineProjectedSize(float4 surface)
{
    const uint sizeDeficit = (uint(-surface.y - 1.0) >> kOutlineSizeDeficitShift) & kOutlineSizeDeficitMask;
    return float(kOutlineSizeDeficitMask - sizeDeficit) / float(kOutlineSizeDeficitMask);
}

uint FaceShadowGroup(float4 surface)
{
    if (!IsToonFaceSurface(surface) || surface.x == 0.0)
    {
        return 0u;
    }
    return UnpackToonNormal(surface.x) >> 16;
}

float3 UnpackNormal(float2 encoded)
{
    const bool toon = encoded.y < 0.0;
    if (toon ? encoded.x == 0.0 : encoded.x < 0.0)
    {
        return float3(0.0, 0.0, 0.0);
    }
    const uint x = toon ? UnpackToonNormal(encoded.x) : uint(encoded.x);
    const uint y = uint(encoded.y < 0.0 ? -encoded.y - 1.0 : encoded.y);
    const float2 oct = float2(uint2(x, y) & 65535u) * (2.0 / 65535.0) - 1.0;
    const float z = 1.0 - abs(oct.x) - abs(oct.y);
    const float2 xy = z < 0.0 ? (1.0 - abs(oct.yx)) * OctSign(oct) : oct;
    return normalize(float3(xy, z));
}

float3 UnpackAlbedo(float packed)
{
    const uint rgb = uint(packed < 0.0 ? -packed - 1.0 : packed);
    return float3(rgb & 255u, (rgb >> 8) & 255u, (rgb >> 16) & 255u) / 255.0;
}
