#pragma once

#include "Widget.h"
#include "String_.h"
#include "SlateDrawData.h"
#include <vector>

namespace libe
{
    class FontFace;

    // Immutable simple left-to-right text, laid out once in pixels on the owning UI thread.
    // Retains outlines, not FontFace. No shaping, fallback or automatic wrapping yet.
    class TextBlock final : public Widget
    {
    public:
        TextBlock(String text, FontFace& font, float pixelHeight, const std::array<float, 4>& color);
        const String& GetText() const noexcept;
        // Logical advance width (including spaces) and line-box height; ink may overhang.
        std::array<float, 2> GetSize() const noexcept;
        // Origin is the top-left line box. Negative ink/origins are clipped at target zero.
        std::vector<SlateColorRect> Paint(int32_t x, int32_t y) const;

    private:
        struct PositionedGlyph
        {
            std::shared_ptr<const GlyphOutline> Outline;
            double X;
            double Baseline;
        };

        String m_text;
        float m_pixelHeight;
        std::array<float, 4> m_color;
        std::array<float, 2> m_size
        {
        };
        std::vector<PositionedGlyph> m_glyphs;
    };
}
