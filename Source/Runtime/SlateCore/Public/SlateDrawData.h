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
        // Linear-light RGB and straight opacity.
        std::array<float, 4> Color;
        std::shared_ptr<class RhiTexture> Texture = nullptr;
        std::shared_ptr<const struct GlyphOutline> Outline = nullptr;
        // Source coordinates: normalized image UVs, or glyph coordinates in em units.
        std::array<float, 4> SourceBounds
        {
            0, 0, 1, 1,
        };
    };

    struct SlatePreparedDraw
    {
        std::array<float, 12> Constants;
        std::shared_ptr<class RhiTexture> Texture = nullptr;
        std::shared_ptr<const struct GlyphOutline> Outline = nullptr;
    };
}
