#pragma once

#include "Matrix.h"
#include "Vector.h"

#include <cstdint>

namespace libe
{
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

        ToonOutlineMethod Method = ToonOutlineMethod::GBuffer;
        uint32_t WidthHalfPixels = 3;
        uint32_t ColorSrgb = 0x26202Cu;
        ToonOutlineWidthMode WidthMode = ToonOutlineWidthMode::ScreenSize;
        bool operator==(const ToonOutlineSettings&) const = default;
    };

    uint32_t GetToonOutlineSizeDeficit(const Vector3f& boundsMinimum, const Vector3f& boundsMaximum,
        const Matrix4x4f& localToClip, uint32_t viewportWidth, uint32_t viewportHeight) noexcept;
}
