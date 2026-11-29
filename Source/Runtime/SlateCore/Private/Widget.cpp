#include "Widget.h"
#include "Panel.h"
#include <cmath>

namespace libe
{
    void Widget::AppendDraws(std::vector<SlateColorRect>&) const
    {
    }

    bool Widget::OnPointerButton(int, float, float, bool)
    {
        return false;
    }

    bool Widget::OnPointerMove(float, float)
    {
        return false;
    }

    bool Widget::OnKey(int, bool)
    {
        return false;
    }

    bool Widget::OnText(int)
    {
        return false;
    }

    void Widget::OnInputCanceled()
    {
    }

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

    SlateSize Widget::Measure() noexcept
    {
        m_desiredSize = MeasureContent();
        return m_desiredSize;
    }

    void Widget::Arrange(const SlateRect& bounds) noexcept
    {
        check(std::isfinite(bounds.X) && std::isfinite(bounds.Y));
        check(std::isfinite(bounds.Width) && bounds.Width >= 0);
        check(std::isfinite(bounds.Height) && bounds.Height >= 0);

        m_bounds = bounds;
        ArrangeChildren(bounds);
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
