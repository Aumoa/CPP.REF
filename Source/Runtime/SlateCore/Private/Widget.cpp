#include "Widget.h"
#include "Panel.h"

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
}
