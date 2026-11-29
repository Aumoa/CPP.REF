#include "ColorBlock.h"
#include <cmath>
#include <stdexcept>

namespace libe
{
    void ColorBlock::AppendDraws(std::vector<SlateColorRect>& draws) const
    {
        const auto bounds = GetBounds();
        draws.push_back(Paint(static_cast<uint32_t>(bounds.X), static_cast<uint32_t>(bounds.Y)));
    }

    ColorBlock::ColorBlock() : ColorBlock(100, 40, std::array<float, 4>
        {
            1, 1, 1, 1,
        })
    {
    }

    void ColorBlock::SetColor(float red, float green, float blue, float alpha)
    {
        const std::array<float, 4> color
        {
            red, green, blue, alpha,
        };
        if (m_color != color)
        {
            m_color = color;
            InvalidatePaint();
        }
    }

    void ColorBlock::SetSize(int width, int height)
    {
        if (width <= 0 || height <= 0)
        {
            throw std::invalid_argument("ColorBlock size must be positive.");
        }
        if (m_width != static_cast<uint32_t>(width) || m_height != static_cast<uint32_t>(height))
        {
            m_width = static_cast<uint32_t>(width);
            m_height = static_cast<uint32_t>(height);
            InvalidateLayout();
        }
    }

    ColorBlock::ColorBlock(uint32_t width, uint32_t height, const std::array<float, 4>& color)
        : m_width(width)
        , m_height(height)
        , m_color(color)
    {
        if (width == 0 || height == 0)
        {
            throw std::invalid_argument("ColorBlock requires nonzero size.");
        }
        for (const auto channel : color)
        {
            if (!std::isfinite(channel) || channel < 0.0f || channel > 1.0f)
            {
                throw std::invalid_argument("ColorBlock color must be finite and in [0, 1].");
            }
        }
    }

    SlateSize ColorBlock::MeasureContent() noexcept
    {
        return SlateSize
        {
            static_cast<float>(m_width), static_cast<float>(m_height),
        };
    }

    void ColorBlock::Paint(SlatePaintContext& context) const
    {
        context.AddRect(GetGeometry(), SlateRect
        {
            0, 0, static_cast<float>(m_width), static_cast<float>(m_height),
        }, Paint(0, 0));
    }

    SlateColorRect ColorBlock::Paint(uint32_t x, uint32_t y) const noexcept
    {
        return SlateColorRect
        {
            .X = x,
            .Y = y,
            .Width = m_width,
            .Height = m_height,
            .Color = m_color,
        };
    }
}
