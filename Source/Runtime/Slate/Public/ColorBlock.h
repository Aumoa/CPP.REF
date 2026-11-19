#pragma once

#include "SlateDrawData.h"
#include "Widget.h"
#include <array>
#include <cstdint>

namespace libe
{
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
