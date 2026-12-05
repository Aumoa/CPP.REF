#pragma once

namespace libe
{
    enum class ShadowMethod
    {
        None,
        ShadowMap,
        RayTraced8,
        RayTraced16Upscaled,
        RayTraced16,
        Adaptive16,
    };

    enum class AmbientOcclusionMethod
    {
        None,
        Ssao,
        RayTraced8,
        RayTraced16Upscaled,
        RayTraced16,
    };

    enum class ReflectionMethod
    {
        None,
        Ssr,
        RayTraced,
    };

    enum class TransparencyMethod
    {
        Rasterized,
        RayTraced,
    };

    constexpr TransparencyMethod ResolveTransparency(TransparencyMethod requested, bool supportsRays) noexcept
    {
        return supportsRays ? requested : TransparencyMethod::Rasterized;
    }

    // Owner-thread settings, copied into each immutable render submission.
    struct RenderSettings
    {
        ShadowMethod Shadows = ShadowMethod::RayTraced16Upscaled;
        AmbientOcclusionMethod AmbientOcclusion = AmbientOcclusionMethod::RayTraced16Upscaled;
        ReflectionMethod Reflections = ReflectionMethod::RayTraced;
        bool SmaaEnabled = true;
        float RayShadowAngularRadiusDegrees = 0.5f;
        TransparencyMethod Transparency = TransparencyMethod::RayTraced;
        bool operator==(const RenderSettings&) const = default;
    };
}
