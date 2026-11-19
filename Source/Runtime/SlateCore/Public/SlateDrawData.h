#pragma once

#include <array>
#include <cstdint>
#include <memory>

namespace libe
{
    struct SlateColorRect
    {
        uint32_t X;
        uint32_t Y;
        uint32_t Width;
        uint32_t Height;
        std::array<float, 4> Color;
        std::shared_ptr<class RhiTexture> Texture = nullptr;
    };

    struct SlatePreparedDraw
    {
        std::array<float, 12> Constants;
        std::shared_ptr<class RhiTexture> Texture = nullptr;
    };
}
