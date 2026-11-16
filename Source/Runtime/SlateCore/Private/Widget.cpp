#include "Widget.h"

namespace libe
{
    Panel* Widget::GetParent() noexcept
    {
        return m_parent;
    }

    const Panel* Widget::GetParent() const noexcept
    {
        return m_parent;
    }
}
