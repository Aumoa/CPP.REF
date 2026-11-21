#include "GlyphWidget.h"
#include <cmath>
#include <stdexcept>
#include <utility>

namespace libe
{
    GlyphWidget::GlyphWidget(std::shared_ptr<const GlyphOutline> outline, float pixelHeight,
        const std::array<float, 4>& color)
        : m_outline(std::move(outline)), m_color(color)
    {
        if (!m_outline || !std::isfinite(pixelHeight) || pixelHeight <= 0 || pixelHeight > 4096)
        {
            throw std::invalid_argument("A glyph outline and pixel height in (0, 4096] are required.");
        }
        for (const float channel : color)
        {
            if (!std::isfinite(channel))
            {
                throw std::invalid_argument("Glyph color must be finite.");
            }
        }
        const auto& bounds = m_outline->Bounds;
        for (const float value : bounds)
        {
            if (!std::isfinite(value))
            {
                throw std::invalid_argument("Glyph bounds must be finite.");
            }
        }
        const float width = std::ceil((bounds[2] - bounds[0]) * pixelHeight);
        const float height = std::ceil((bounds[3] - bounds[1]) * pixelHeight);
        if (width < 0 || height < 0 || width > 65534 || height > 65534)
        {
            throw std::invalid_argument("Glyph bounds exceed the supported range.");
        }
        if (!m_outline->Curves.empty())
        {
            m_width = static_cast<uint32_t>(width) + 2;
            m_height = static_cast<uint32_t>(height) + 2;
        }
        m_sourceBounds = std::array<float, 4>
        {
            bounds[0] - 1 / pixelHeight, bounds[1] - 1 / pixelHeight,
            bounds[0] + (width + 1) / pixelHeight, bounds[1] + (height + 1) / pixelHeight,
        };
    }

    SlateColorRect GlyphWidget::Paint(uint32_t x, uint32_t y) const noexcept
    {
        return SlateColorRect
        {
            .X = x,
            .Y = y,
            .Width = m_width,
            .Height = m_height,
            .Color = m_color,
            .Outline = m_outline,
            .SourceBounds = m_sourceBounds,
        };
    }
}
