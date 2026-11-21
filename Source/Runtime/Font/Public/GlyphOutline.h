#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace libe
{
    // Quadratic Bezier in em units, with Y increasing downward. Segments are Y-monotone.
    struct GlyphCurve
    {
        std::array<float, 2> Start;
        std::array<float, 2> Control;
        std::array<float, 2> End;
    };

    // Published through shared_ptr<const GlyphOutline>; independent of face lifetime.
    struct GlyphOutline
    {
        static constexpr uint32_t kBandCount = 32;

        uint32_t GlyphIndex = 0;
        float AdvanceX = 0;
        // Zero means size independent. A hinted outline must be drawn at its requested pixel size.
        uint32_t PixelHeight = 0;
        std::array<float, 4> Bounds
        {
        };
        bool EvenOddFill = false;
        std::vector<GlyphCurve> Curves;
        std::array<std::vector<uint32_t>, kBandCount> Bands
        {
        };
    };
}
