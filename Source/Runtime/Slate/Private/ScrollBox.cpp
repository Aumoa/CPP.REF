#include "ScrollBox.h"
#include "LayoutAxis.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace libe
{
    bool ScrollBox::IsHorizontal() const noexcept
    {
        return m_horizontal;
    }

    void ScrollBox::SetHorizontal(bool horizontal) noexcept
    {
        if (m_horizontal != horizontal)
        {
            m_horizontal = horizontal;
            m_scrollOffset = 0;
            InvalidateLayout();
        }
    }

    float ScrollBox::GetScrollOffset() const noexcept
    {
        return m_scrollOffset;
    }

    void ScrollBox::SetScrollOffset(float offset)
    {
        if (!std::isfinite(offset))
        {
            throw std::invalid_argument("Scroll offset must be finite.");
        }
        UpdateScrollOffset(offset);
    }

    bool ScrollBox::ScrollBy(float delta)
    {
        if (!std::isfinite(delta))
        {
            throw std::invalid_argument("Scroll delta must be finite.");
        }
        return UpdateScrollOffset(static_cast<double>(m_scrollOffset) + delta);
    }

    bool ScrollBox::OnPointerWheel(float, float, float horizontal, float vertical, bool isPrecise)
    {
        constexpr float kWheelStep = 48;
        const float delta = m_horizontal && horizontal != 0 ? horizontal : -vertical;
        return delta != 0 && ScrollBy(delta * (isPrecise ? 1 : kWheelStep));
    }

    bool ScrollBox::UpdateScrollOffset(double offset) noexcept
    {
        const auto value = static_cast<float>(std::clamp(offset, 0.0, static_cast<double>(GetMaximumScrollOffset())));
        if (m_scrollOffset == value)
        {
            return false;
        }

        m_scrollOffset = value;
        InvalidateLayout(LayoutInvalidation::Arrange);
        return true;
    }

    float ScrollBox::GetMaximumScrollOffset() noexcept
    {
        const auto& bounds = GetBounds();
        const slate::LayoutAxis axis(m_horizontal);
        return std::max(0.0f, axis.Main(Measure()) - axis.Main(bounds.Width, bounds.Height));
    }

    SlateSize ScrollBox::MeasureContent() noexcept
    {
        const slate::LayoutAxis axis(m_horizontal);
        float main = 0;
        float cross = 0;
        for (std::size_t index = 0; index < GetChildCount(); ++index)
        {
            const auto desired = GetChild(index)->Measure();
            main += axis.Main(desired);
            cross = std::max(cross, axis.Cross(desired));
        }
        return axis.Size(main, cross);
    }

    void ScrollBox::ArrangeChildren(const SlateRect& bounds) noexcept
    {
        m_scrollOffset = std::min(m_scrollOffset, GetMaximumScrollOffset());

        const slate::LayoutAxis axis(m_horizontal);
        float offset = -m_scrollOffset;
        for (std::size_t index = 0; index < GetChildCount(); ++index)
        {
            auto* child = GetChild(index);
            const float length = axis.Main(child->GetDesiredSize());
            child->Arrange(axis.Slice(bounds, offset, length));
            offset += length;
        }
    }
}
