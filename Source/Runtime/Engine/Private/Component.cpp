#include "Component.h"

namespace libe
{
    Component::Component() noexcept = default;
    Component::~Component() noexcept = default;

    void Component::Tick(float deltaTime)
    {
        (void)deltaTime;
    }

    bool Component::IsTickEnabled() const noexcept
    {
        return m_isTickEnabled;
    }

    void Component::SetTickEnabled(bool enabled) noexcept
    {
        m_isTickEnabled = enabled;
    }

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
