#pragma once

// Toon Y holds the normal, face bit and projected outline size.
// Toon X holds the remaining normal and either face group or lighting parameters.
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

float2 PackToonSurfaceNormal(uint2 normal, bool hasNormal, uint shadingModel, uint outlineSizeDeficit,
    uint faceShadowGroup, bool occludesToonFace, float toonShadowStrength, float toonLightFeather)
{
    const uint face = shadingModel == kSurfaceToonFace ? kToonFaceBit : 0u;
    const uint outline = outlineSizeDeficit << kOutlineSizeDeficitShift;
    float2 encoded = float2(0.0, -float(((hasNormal ? normal.y : 0u) | face | outline) + 1u));
    if (shadingModel == kSurfaceToonFace)
    {
        encoded.x = hasNormal ? PackToonNormal(normal.x | (faceShadowGroup << 16)) : 0.0;
    }
    else
    {
        const uint occluder = occludesToonFace ? kToonFaceOccluderBit : 0u;
        // Reserve zero for the legacy ramp; the other codes represent [0, 1].
        const uint shadow = toonShadowStrength < 0.0 ? 0u :
            uint(round(saturate(toonShadowStrength) * kToonShadowStrengthSteps)) + 1u;
        const uint feather = uint(round(saturate(toonLightFeather) * kToonLightFeatherSteps));
        encoded.x = hasNormal ? PackToonNormal(normal.x | occluder |
            (shadow << kToonShadowStrengthShift) | (feather << kToonLightFeatherShift)) : 0.0;
    }
    return encoded;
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
