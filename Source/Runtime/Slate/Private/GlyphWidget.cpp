#include "GlyphWidget.h"
#include <cmath>
#include <stdexcept>
#include <utility>

namespace libe
{
    void GlyphWidget::AppendDraws(std::vector<SlateColorRect>& draws) const
    {
        const auto bounds = GetBounds();
        draws.push_back(Paint(static_cast<uint32_t>(bounds.X), static_cast<uint32_t>(bounds.Y)));
    }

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
        if (m_outline->PixelHeight != 0 && pixelHeight != static_cast<float>(m_outline->PixelHeight))
        {
            throw std::invalid_argument("Hinted outlines must be drawn at their requested pixel height.");
        }
        const auto& bounds = m_outline->Bounds;
        for (const float value : bounds)
        {
            if (!std::isfinite(value))
            {
                throw std::invalid_argument("Glyph bounds must be finite.");
            }
        }
        // Preserve the outline's phase relative to the pixel grid, especially after grid fitting.
        const float left = std::floor(bounds[0] * pixelHeight);
        const float top = std::floor(bounds[1] * pixelHeight);
        const float width = std::ceil(bounds[2] * pixelHeight) - left;
        const float height = std::ceil(bounds[3] * pixelHeight) - top;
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
            (left - 1) / pixelHeight, (top - 1) / pixelHeight,
            (left + width + 1) / pixelHeight, (top + height + 1) / pixelHeight,
        };
    }

    SlateSize GlyphWidget::MeasureContent() noexcept
    {
        return SlateSize
        {
            static_cast<float>(m_width), static_cast<float>(m_height),
        };
    }

    void GlyphWidget::Paint(SlatePaintContext& context) const
    {
        if (m_outline->PixelHeight != 0 && GetGeometry().Scale != 1)
        {
            throw std::invalid_argument("Hinted outlines require an output scale of one.");
        }

        context.AddRect(GetGeometry(), SlateRect
        {
            0, 0, static_cast<float>(m_width), static_cast<float>(m_height),
        }, Paint(0, 0));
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
