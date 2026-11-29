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

        Measure();
        if (m_arrangeDirty || m_bounds != bounds)
        {
            m_bounds = bounds;
            ArrangeChildren(bounds);
            m_arrangeDirty = false;
        }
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
