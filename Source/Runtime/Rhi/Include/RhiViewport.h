#pragma once

#include <cstdint>

namespace libe
{
    // Pixel rectangle with a top-left origin; depth is always [0, 1].
    struct RhiViewport
    {
        uint32_t X = 0;
        uint32_t Y = 0;
        uint32_t Width = 0;
        uint32_t Height = 0;

        constexpr bool IsEmpty() const noexcept
        {
            return Width == 0 || Height == 0;
        }

        constexpr bool Fits(uint32_t width, uint32_t height) const noexcept
        {
            return !IsEmpty() && X <= width && Y <= height && Width <= width - X && Height <= height - Y;
        }
    };
}
