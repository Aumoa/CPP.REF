#include "WrapBox.h"
#include "LayoutAxis.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace libe
{
    bool WrapBox::IsHorizontal() const noexcept
    {
        return m_horizontal;
    }

    void WrapBox::SetHorizontal(bool horizontal) noexcept
    {
        if (m_horizontal != horizontal)
        {
            m_horizontal = horizontal;
            InvalidateLayout();
        }
    }

    float WrapBox::GetPreferredWrapExtent() const noexcept
    {
        return m_wrapExtent;
    }

    void WrapBox::SetPreferredWrapExtent(float extent)
    {
        if (!std::isfinite(extent) || extent < 0)
        {
            throw std::invalid_argument("WrapBox extent must be finite and nonnegative.");
        }
        if (m_wrapExtent != extent)
        {
            m_wrapExtent = extent;
            InvalidateLayout();
        }
    }

    void WrapBox::SetSpacing(float items, float lines)
    {
        if (!std::isfinite(items) || !std::isfinite(lines) || items < 0 || lines < 0)
        {
            throw std::invalid_argument("WrapBox spacing must be finite and nonnegative.");
        }
        if (m_itemSpacing != items || m_lineSpacing != lines)
        {
            m_itemSpacing = items;
            m_lineSpacing = lines;
            InvalidateLayout();
        }
    }

    WrapBox::Line WrapBox::MeasureLine(std::size_t first, float extent) const noexcept
    {
        const slate::LayoutAxis axis(m_horizontal);
        const auto initial = GetChild(first)->GetDesiredSize();
        double main = axis.Main(initial);
        float cross = axis.Cross(initial);
        auto index = first + 1;
        for (; index < GetChildCount(); ++index)
        {
            const auto size = GetChild(index)->GetDesiredSize();
            const double next = main + m_itemSpacing + axis.Main(size);
            if (next > extent)
            {
                break;
            }
            main = next;
            cross = std::max(cross, axis.Cross(size));
        }
        return Line
        {
            index, axis.Size(static_cast<float>(main), cross),
        };
    }

    SlateSize WrapBox::MeasureContent() noexcept
    {
        const slate::LayoutAxis axis(m_horizontal);
        const float extent = m_wrapExtent > 0 ? m_wrapExtent : std::numeric_limits<float>::infinity();
        for (std::size_t index = 0; index < GetChildCount(); ++index)
        {
            GetChild(index)->Measure();
        }

        float main = 0;
        float cross = 0;
        for (std::size_t first = 0; first < GetChildCount();)
        {
            const auto line = MeasureLine(first, extent);
            main = std::max(main, axis.Main(line.Desired));
            cross += axis.Cross(line.Desired);
            first = line.End;
            if (first < GetChildCount())
            {
                cross += m_lineSpacing;
            }
        }
        return axis.Size(main, cross);
    }

    void WrapBox::ArrangeChildren(const SlateRect& bounds) noexcept
    {
        const slate::LayoutAxis axis(m_horizontal);
        const slate::LayoutAxis crossAxis(!m_horizontal);
        const float extent = axis.Main(bounds.Width, bounds.Height);
        float cross = 0;
        for (std::size_t first = 0; first < GetChildCount();)
        {
            const auto line = MeasureLine(first, extent);
            const float lineExtent = axis.Cross(line.Desired);
            const auto lineBounds = crossAxis.Slice(bounds, cross, lineExtent);
            double main = 0;
            for (auto index = first; index < line.End; ++index)
            {
                auto* child = GetChild(index);
                const float size = std::min(axis.Main(child->GetDesiredSize()), extent);
                child->Arrange(axis.Slice(lineBounds, static_cast<float>(main), size));
                main += static_cast<double>(size) + m_itemSpacing;
            }
            cross += lineExtent + m_lineSpacing;
            first = line.End;
        }
    }
}
