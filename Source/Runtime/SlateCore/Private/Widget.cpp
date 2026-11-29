#include "Widget.h"
#include "Panel.h"
#include <cmath>

namespace libe
{
    void Widget::OnDestroy() noexcept
    {
        if (m_parent != nullptr)
        {
            m_parent->RemoveChild(*this);
        }

        DestroyChildren();
    }

    void Widget::DestroyChildren() noexcept
    {
    }

    Panel* Widget::GetParent() noexcept
    {
        return m_parent;
    }

    const Panel* Widget::GetParent() const noexcept
    {
        return m_parent;
    }

    void Widget::InvalidateLayout(LayoutInvalidation reason) noexcept
    {
        for (Widget* widget = this; widget != nullptr; widget = widget->m_parent)
        {
            widget->m_arrangeDirty = true;
            if (reason == LayoutInvalidation::Measure)
            {
                widget->m_measureDirty = true;
            }
        }
    }

    SlateSize Widget::Measure() noexcept
    {
        if (m_measureDirty)
        {
            m_desiredSize = MeasureContent();
            m_measureDirty = false;
        }

        return m_desiredSize;
    }

    void Widget::Arrange(const SlateRect& bounds) noexcept
    {
        check(std::isfinite(bounds.X) && std::isfinite(bounds.Y));
        check(std::isfinite(bounds.Width) && bounds.Width >= 0);
        check(std::isfinite(bounds.Height) && bounds.Height >= 0);

        if (m_parent != nullptr)
        {
            const auto parentBounds = m_parent->GetBounds();
            ArrangeInternal(bounds, m_parent->GetGeometry().MakeChild(SlateRect
            {
                bounds.X - parentBounds.X, bounds.Y - parentBounds.Y, bounds.Width, bounds.Height,
            }));
        }
        else if (m_hasRootGeometry)
        {
            auto geometry = m_geometry;
            geometry.LocalSize = SlateSize
            {
                bounds.Width, bounds.Height,
            };
            ArrangeInternal(bounds, geometry);
        }
        else
        {
            ArrangeInternal(bounds, SlateGeometry
            {
                .LocalSize =
                {
                    bounds.Width, bounds.Height,
                },
                .Origin =
                {
                    bounds.X, bounds.Y,
                },
                .ClipRect = bounds,
            });
        }
    }

    void Widget::ArrangeGeometry(const SlateGeometry& geometry, SlatePoint layoutOrigin) noexcept
    {
        check(m_parent == nullptr);
        check(std::isfinite(geometry.Scale) && geometry.Scale > 0);
        check(std::isfinite(geometry.Origin.X) && std::isfinite(geometry.Origin.Y));
        check(std::isfinite(geometry.LocalSize.Width) && geometry.LocalSize.Width >= 0);
        check(std::isfinite(geometry.LocalSize.Height) && geometry.LocalSize.Height >= 0);
        m_hasRootGeometry = true;
        ArrangeInternal(SlateRect
        {
            layoutOrigin.X, layoutOrigin.Y, geometry.LocalSize.Width, geometry.LocalSize.Height,
        }, geometry);
    }

    void Widget::ArrangeInternal(const SlateRect& bounds, const SlateGeometry& geometry) noexcept
    {
        Measure();
        if (m_arrangeDirty || m_bounds != bounds || m_geometry != geometry)
        {
            m_bounds = bounds;
            m_geometry = geometry;
            ArrangeChildren(bounds);
            m_arrangeDirty = false;
        }
    }

    const SlateGeometry& Widget::GetGeometry() const noexcept
    {
        return m_geometry;
    }

    void Widget::Paint(SlatePaintContext&) const
    {
    }

    SlatePoint Widget::RootToLayout(SlatePoint point) const noexcept
    {
        const auto local = m_geometry.RootToLocal(point);
        return SlatePoint
        {
            local.X + m_bounds.X, local.Y + m_bounds.Y,
        };
    }

    bool Widget::ContainsRect(const SlateRect& layoutRect, float x, float y) const noexcept
    {
        const auto point = RootToLayout(SlatePoint
        {
            x, y,
        });
        return ContainsPoint(x, y) && layoutRect.Contains(point.X, point.Y);
    }

    bool Widget::ContainsPoint(float x, float y) const noexcept
    {
        return m_geometry.Contains(SlatePoint
        {
            x, y,
        });
    }

    bool Widget::HasPendingLayout() const noexcept
    {
        return m_measureDirty || m_arrangeDirty;
    }

    SlateSize Widget::GetDesiredSize() const noexcept
    {
        return m_desiredSize;
    }

    SlateRect Widget::GetBounds() const noexcept
    {
        return m_bounds;
    }

    SlateSize Widget::MeasureContent() noexcept
    {
        return {};
    }

    void Widget::ArrangeChildren(const SlateRect&) noexcept
    {
    }
}
