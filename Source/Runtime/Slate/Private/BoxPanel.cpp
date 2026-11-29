#include "BoxPanel.h"
#include "LayoutAxis.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace libe
{
    BoxPanel::BoxPanel(bool horizontal) noexcept
        : m_horizontal(horizontal)
    {
    }

    SharedRef<Widget> BoxPanel::AddStretchChild(const SharedRef<Widget>& child, float weight)
    {
        if (!std::isfinite(weight) || weight <= 0)
        {
            throw std::invalid_argument("A stretch slot requires a finite positive weight.");
        }

        return AttachChild(child, weight);
    }

    float BoxPanel::GetSpacing() const noexcept
    {
        return m_spacing;
    }

    void BoxPanel::SetSpacing(float spacing)
    {
        if (!std::isfinite(spacing) || spacing < 0)
        {
            throw std::invalid_argument("Box spacing must be finite and nonnegative.");
        }

        if (m_spacing != spacing)
        {
            m_spacing = spacing;
            InvalidateLayout();
        }
    }

    SlateSize BoxPanel::MeasureContent() noexcept
    {
        const slate::LayoutAxis axis(m_horizontal);
        const auto count = GetChildCount();
        float main = 0;
        float cross = 0;
        for (std::size_t index = 0; index < count; ++index)
        {
            const auto size = GetChild(index)->Measure();
            main += axis.Main(size);
            cross = std::max(cross, axis.Cross(size));
        }

        if (count > 1)
        {
            main += m_spacing * static_cast<float>(count - 1);
        }

        return axis.Size(main, cross);
    }

    void BoxPanel::ArrangeChildren(const SlateRect& bounds) noexcept
    {
        const auto count = GetChildCount();
        const slate::LayoutAxis axis(m_horizontal);
        const float extent = axis.Main(bounds.Width, bounds.Height);
        const float gaps = count > 1 ? static_cast<float>(count - 1) : 0;
        const float spacing = gaps > 0 ? std::min(m_spacing, extent / gaps) : 0;
        const float usable = std::max(0.0f, extent - spacing * gaps);
        double content = 0;
        double weights = 0;
        for (std::size_t index = 0; index < count; ++index)
        {
            const float weight = GetChildLayoutWeight(index);
            if (weight > 0)
            {
                weights += weight;
            }
            else
            {
                content += axis.Main(GetChild(index)->GetDesiredSize());
            }
        }

        const double contentScale = content > usable ? usable / content : 1;
        const double remaining = std::max(0.0, usable - content);
        const double stretchUnit = weights > 0 ? remaining / weights : 0;
        float offset = 0;
        for (std::size_t index = 0; index < count; ++index)
        {
            auto* child = GetChild(index);
            const float weight = GetChildLayoutWeight(index);
            const double requested = weight > 0
                ? weight * stretchUnit
                : axis.Main(child->GetDesiredSize()) * contentScale;
            const float length = std::min(static_cast<float>(requested), extent - offset);
            child->Arrange(axis.Slice(bounds, offset, length));
            offset = std::min(extent, offset + length + spacing);
        }
    }
}
