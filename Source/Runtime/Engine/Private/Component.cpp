#include "Component.h"
#include "Archive.h"
#include "Actor.h"

namespace libe
{
    void Component::Serialize(Archive& archive)
    {
        Object::Serialize(archive);
        archive << m_isTickEnabled;
    }

    SharedPtr<GameViewport> Component::GetGameViewport() noexcept
    {
        return GetOwner() ? GetOwner()->GetGameViewport() : SharedPtr<GameViewport>();
    }

    Component::Component() noexcept = default;
    Component::~Component() noexcept = default;

    void Component::OnDestroy() noexcept
    {
        if (m_owner != nullptr)
        {
            m_owner->InvalidateComponent(*this);
        }
    }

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

    bool Component::IsAttached() const noexcept
    {
        const auto* referencer = GetReferencer();
        return m_owner != nullptr && m_owner->CanAccessComponents() &&
            (referencer == nullptr || referencer->IsAlive());
    }
}
