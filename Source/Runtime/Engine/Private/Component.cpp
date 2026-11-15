#include <Component.h>

namespace libe
{
    Component::Component() noexcept = default;
    Component::~Component() noexcept = default;

    Actor* Component::GetOwner() noexcept
    {
        return m_owner;
    }

    const Actor* Component::GetOwner() const noexcept
    {
        return m_owner;
    }

    ComponentHandle Component::GetHandle() const noexcept
    {
        return m_handle;
    }
}
