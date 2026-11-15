#include <Actor.h>

namespace libe
{
    Actor::Actor() noexcept = default;

    Actor::~Actor() noexcept = default;

    Scene* Actor::GetScene() noexcept
    {
        return m_scene;
    }

    const Scene* Actor::GetScene() const noexcept
    {
        return m_scene;
    }

    ActorHandle Actor::GetHandle() const noexcept
    {
        return m_handle;
    }

    TransformF& Actor::GetTransform() noexcept
    {
        return m_transform;
    }

    const TransformF& Actor::GetTransform() const noexcept
    {
        return m_transform;
    }

    void Actor::SetTransform(const TransformF& transform) noexcept
    {
        m_transform = transform;
    }
}
