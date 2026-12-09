#pragma once

#include "BuildConfig.h"

#include <cstdint>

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

    enum class ToneMappingMethod
    {
        Clamp,
        Neutral,
    };

    enum class ExposureMode
    {
        Manual,
        Automatic,
    };

    struct ToneMappingSettings
    {
        static constexpr float kMinExposureStops = -8.0f;
        static constexpr float kMaxExposureStops = 8.0f;

        ToneMappingMethod Method = ToneMappingMethod::Neutral;
        ExposureMode Exposure = ExposureMode::Automatic;
        float ExposureStops = 0.0f;
        bool operator==(const ToneMappingSettings&) const = default;
    };

    struct LensFlareSettings
    {
        static constexpr float kMaxIntensity = 2.0f;

        bool Enabled = true;
        float Intensity = 1.0f;
        bool operator==(const LensFlareSettings&) const = default;
    };

    struct BloomSettings
    {
        static constexpr float kMaxIntensity = 2.0f;

        bool Enabled = true;
        float Intensity = 0.3f;
        bool operator==(const BloomSettings&) const = default;
    };

    enum class ToonOutlineMethod
    {
        None,
        Legacy,
        GBuffer,
    };

    enum class ToonOutlineWidthMode
    {
        Fixed,
        ScreenSize,
    };

    struct ToonOutlineSettings
    {
        static constexpr uint32_t kMinWidthHalfPixels = 1;
        static constexpr uint32_t kMaxWidthHalfPixels = 8;

        ToonOutlineMethod Method = LIBE_WITH_TOON_RENDERING ? ToonOutlineMethod::GBuffer : ToonOutlineMethod::None;
        uint32_t WidthHalfPixels = 3;
        uint32_t ColorSrgb = 0x26202Cu;
        ToonOutlineWidthMode WidthMode = ToonOutlineWidthMode::ScreenSize;
        bool operator==(const ToonOutlineSettings&) const = default;
    };

    // Owner-thread settings, copied into each immutable render submission.
    struct RenderSettings
    {
        ShadowMethod Shadows = ShadowMethod::RayTraced16Upscaled;
        AmbientOcclusionMethod AmbientOcclusion = AmbientOcclusionMethod::RayTraced16Upscaled;
        ReflectionMethod Reflections = ReflectionMethod::RayTraced;
        bool SmaaEnabled = true;
        float RayShadowAngularRadiusDegrees = 0.5f;
        TransparencyMethod Transparency = TransparencyMethod::RayTraced;
        ToonOutlineSettings ToonOutline;
        ToneMappingSettings ToneMapping = {};
        LensFlareSettings LensFlare = {};
        BloomSettings Bloom = {};
        bool operator==(const RenderSettings&) const = default;
    };
}
