#include "Border.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace libe
{
    Border::Border() noexcept : Panel(1)
    {
    }

    void Border::SetPadding(float horizontal, float vertical)
    {
        if (!std::isfinite(horizontal) || !std::isfinite(vertical) || horizontal < 0 || vertical < 0)
        {
            throw std::invalid_argument("Border padding must be finite and nonnegative.");
        }

        if (m_horizontalPadding != horizontal || m_verticalPadding != vertical)
        {
            m_horizontalPadding = horizontal;
            m_verticalPadding = vertical;
            InvalidateLayout();
        }
    }

    void Border::SetBackground(const std::array<float, 4>& color)
    {
        for (const auto channel : color)
        {
            if (!std::isfinite(channel) || channel < 0 || channel > 1)
            {
                throw std::invalid_argument("Border color must be finite and in [0, 1].");
            }
        }

        if (m_background != color)
        {
            m_background = color;
            InvalidatePaint();
        }
    }

    SlateSize Border::MeasureContent() noexcept
    {
        const auto child = GetChildCount() == 0 ? SlateSize() : GetChild(0)->Measure();
        return SlateSize
        {
            child.Width + 2 * m_horizontalPadding, child.Height + 2 * m_verticalPadding,
        };
    }

    void Border::ArrangeChildren(const SlateRect& bounds) noexcept
    {
        if (GetChildCount() != 0)
        {
            const float horizontal = std::min(m_horizontalPadding, bounds.Width * 0.5f);
            const float vertical = std::min(m_verticalPadding, bounds.Height * 0.5f);
            GetChild(0)->Arrange(SlateRect
            {
                bounds.X + horizontal, bounds.Y + vertical,
                bounds.Width - 2 * horizontal, bounds.Height - 2 * vertical,
            });
        }
    }

    void Border::Paint(SlatePaintContext& context) const
    {
        if (m_background[3] > 0)
        {
            const auto size = GetGeometry().LocalSize;
            context.AddRect(GetGeometry(), SlateRect
            {
                0, 0, size.Width, size.Height,
            }, SlateColorRect
            {
                .Color = m_background,
            });
        }
    }
}
