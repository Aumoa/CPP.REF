#pragma once

#include "Widget.h"
#include <array>
#include <cstdint>

namespace libe
{
    // Color and fixed pixel dimensions for the initial UI bootstrap.
    struct SlateColorRect
    {
        uint32_t X;
        uint32_t Y;
        uint32_t Width;
        uint32_t Height;
        std::array<float, 4> Color;
    };

    class ColorBlock final : public Widget
    {
    public:
        ColorBlock(uint32_t width, uint32_t height, const std::array<float, 4>& color);
        SlateColorRect Paint(uint32_t x, uint32_t y) const noexcept;

    private:
        uint32_t m_width;
        uint32_t m_height;
        std::array<float, 4> m_color;
    };
}
