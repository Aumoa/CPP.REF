#pragma once

#include "Widget.h"
#include "GlyphOutline.h"
#include "SlateDrawData.h"

namespace libe
{
    // One glyph, positioned by its bounding box. A future TextBlock uses bearings and advance
    // for baseline-relative placement and shaping. Display size never changes the cached outline.
    class GlyphWidget final : public Widget
    {
    public:
        GlyphWidget(std::shared_ptr<const GlyphOutline> outline, float pixelHeight,
            const std::array<float, 4>& color);
        SlateColorRect Paint(uint32_t x, uint32_t y) const noexcept;

    private:
        std::shared_ptr<const GlyphOutline> m_outline;
        std::array<float, 4> m_color;
        std::array<float, 4> m_sourceBounds;
        uint32_t m_width = 0;
        uint32_t m_height = 0;
    };
}
