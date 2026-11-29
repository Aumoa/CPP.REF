#include "Splitter.h"
#include "LayoutAxis.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace libe
{
    Splitter::Splitter() noexcept
        : Panel(2)
    {
    }

    bool Splitter::IsHorizontal() const noexcept
    {
        return m_horizontal;
    }

    void Splitter::SetHorizontal(bool horizontal) noexcept
    {
        if (m_horizontal != horizontal)
        {
            ResetHandle();
            m_horizontal = horizontal;
            InvalidateLayout();
        }
    }

    float Splitter::GetRatio() const noexcept
    {
        return m_ratio;
    }

    void Splitter::SetRatio(float ratio)
    {
        if (!std::isfinite(ratio) || ratio < 0 || ratio > 1)
        {
            throw std::invalid_argument("Splitter ratio must be between zero and one.");
        }

        ResetHandle();
        m_ratio = ratio;
        InvalidateLayout(LayoutInvalidation::Arrange);
    }

    void Splitter::SetMinimumSizes(float first, float second)
    {
        if (!std::isfinite(first) || !std::isfinite(second) || first < 0 || second < 0)
        {
            throw std::invalid_argument("Splitter minimum sizes must be finite and nonnegative.");
        }

        ResetHandle();
        m_firstMinimum = first;
        m_secondMinimum = second;
        InvalidateLayout();
    }

    void Splitter::PaintOverlay(SlatePaintContext& context) const
    {
        const auto bounds = context.GetLayoutGeometry(m_handleBounds).GetRootBounds();
        const auto x = std::lround(bounds.X);
        const auto y = std::lround(bounds.Y);
        const auto left = std::max(0L, x);
        const auto top = std::max(0L, y);
        const auto right = std::max(left, x + std::lround(bounds.Width));
        const auto bottom = std::max(top, y + std::lround(bounds.Height));
        context.AddRootRect(SlateColorRect
        {
            .X = static_cast<uint32_t>(left),
            .Y = static_cast<uint32_t>(top),
            .Width = static_cast<uint32_t>(right - left),
            .Height = static_cast<uint32_t>(bottom - top),
            .Color = m_drag ? std::array<float, 4>
            {
                0.15f, 0.42f, 0.72f, 1,
            } : std::array<float, 4>
            {
                0.18f, 0.18f, 0.18f, 1,
            },
        });
    }

    SlateSize Splitter::MeasureContent() noexcept
    {
        auto* first = GetChild(0);
        if (first == nullptr)
        {
            return {};
        }

        const auto firstSize = first->Measure();
        auto* second = GetChild(1);
        if (second == nullptr)
        {
            return firstSize;
        }

        const slate::LayoutAxis axis(m_horizontal);
        const auto secondSize = second->Measure();
        const float main = std::max(axis.Main(firstSize), m_firstMinimum)
            + kHandleSize + std::max(axis.Main(secondSize), m_secondMinimum);
        return axis.Size(main, std::max(axis.Cross(firstSize), axis.Cross(secondSize)));
    }

    void Splitter::ArrangeChildren(const SlateRect& bounds) noexcept
    {
        if (m_drag && m_drag->Bounds != bounds)
        {
            m_drag.reset();
        }

        auto* first = GetChild(0);
        auto* second = GetChild(1);
        if (second == nullptr)
        {
            m_handleBounds = {};
            if (first != nullptr)
            {
                first->Arrange(bounds);
            }

            return;
        }

        const slate::LayoutAxis axis(m_horizontal);
        const float extent = axis.Main(bounds.Width, bounds.Height);
        const float handle = std::min(kHandleSize, extent);
        const float usable = extent - handle;
        const double minimumTotal = static_cast<double>(m_firstMinimum) + m_secondMinimum;
        const float firstLength = minimumTotal > usable
            ? static_cast<float>(usable * (m_firstMinimum / minimumTotal))
            : std::clamp(usable * m_ratio, m_firstMinimum, std::max(m_firstMinimum, usable - m_secondMinimum));

        m_handleBounds = axis.Slice(bounds, firstLength, handle);
        first->Arrange(axis.Slice(bounds, 0, firstLength));
        second->Arrange(axis.Slice(bounds, firstLength + handle, usable - firstLength));
    }

    std::array<float, 2> Splitter::GetMinimumSizes() const noexcept
    {
        return {m_firstMinimum, m_secondMinimum};
    }

    SlateRect Splitter::GetHandleBounds() const noexcept
    {
        return m_handleBounds;
    }

    bool Splitter::BeginDrag(float x, float y) noexcept
    {
        if (m_drag || !ContainsPoint(x, y))
        {
            return false;
        }

        const auto local = GetGeometry().RootToLocal(SlatePoint
        {
            x, y,
        });
        x = local.X + GetBounds().X;
        y = local.Y + GetBounds().Y;
        if (!m_handleBounds.Contains(x, y))
        {
            return false;
        }

        const slate::LayoutAxis axis(m_horizontal);
        const auto bounds = GetBounds();
        const float usable = axis.Main(bounds.Width, bounds.Height) - kHandleSize;
        if (usable <= static_cast<double>(m_firstMinimum) + m_secondMinimum)
        {
            return false;
        }

        const auto first = GetChild(0)->GetBounds();
        m_drag = Drag
        {
            .Bounds = bounds,
            .StartPosition = axis.Position(x, y),
            .StartLength = axis.Main(first.Width, first.Height),
            .StartRatio = m_ratio,
        };
        InvalidatePaint();
        return true;
    }

    bool Splitter::DragTo(float x, float y) noexcept
    {
        if (!m_drag)
        {
            return false;
        }

        const slate::LayoutAxis axis(m_horizontal);
        const auto bounds = GetBounds();
        const float usable = axis.Main(bounds.Width, bounds.Height) - kHandleSize;
        const auto local = GetGeometry().RootToLocal(SlatePoint
        {
            x, y,
        });
        const float delta = axis.Position(local.X + bounds.X, local.Y + bounds.Y) - m_drag->StartPosition;
        if (delta == 0)
        {
            m_ratio = m_drag->StartRatio;
        }
        else
        {
            const float length = std::clamp(m_drag->StartLength + delta,
                m_firstMinimum, std::max(m_firstMinimum, usable - m_secondMinimum));
            m_ratio = length / usable;
        }

        InvalidateLayout(LayoutInvalidation::Arrange);
        Arrange(bounds);
        return true;
    }

    void Splitter::EndDrag() noexcept
    {
        m_drag.reset();
        InvalidatePaint();
    }

    void Splitter::CancelDrag() noexcept
    {
        if (m_drag)
        {
            m_ratio = m_drag->StartRatio;
            m_drag.reset();
            InvalidateLayout(LayoutInvalidation::Arrange);
            Arrange(GetBounds());
        }
    }

    void Splitter::OnChildrenChanged() noexcept
    {
        ResetHandle();
    }

    void Splitter::ResetHandle() noexcept
    {
        if (m_drag)
        {
            m_ratio = m_drag->StartRatio;
            m_drag.reset();
        }

        m_handleBounds = {};
    }
}
