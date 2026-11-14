#include <Actor.h>

namespace libe
{
    Actor::Actor() noexcept = default;

    Actor::~Actor() noexcept = default;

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
