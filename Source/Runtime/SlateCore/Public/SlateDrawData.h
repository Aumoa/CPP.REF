#pragma once

#include <array>
#include <cstdint>

namespace libe
{
    struct SlateColorRect
    {
        uint32_t X;
        uint32_t Y;
        uint32_t Width;
        uint32_t Height;
        std::array<float, 4> Color;
    };

    struct SlatePreparedDraw
    {
        std::array<float, 8> Constants;
    };
}
