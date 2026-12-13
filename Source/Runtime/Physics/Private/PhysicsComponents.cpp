#include "BoxColliderComponent.h"
#include "RigidBodyComponent.h"
#include <cmath>
#include <stdexcept>

namespace libe
{
    Vector3f BoxColliderComponent::GetSize() const noexcept
    {
        return m_size;
    }

    void BoxColliderComponent::SetSize(const Vector3f& size)
    {
        if (!std::isfinite(size[0]) || !std::isfinite(size[1]) || !std::isfinite(size[2]) ||
            size[0] <= 0.0f || size[1] <= 0.0f || size[2] <= 0.0f)
        {
            throw std::invalid_argument("Box collider size must be finite and positive on each axis.");
        }
        m_size = size;
    }

    uint32_t BoxColliderComponent::GetCollisionLayers() const noexcept
    {
        return m_collisionLayers;
    }

    void BoxColliderComponent::SetCollisionLayers(uint32_t layers) noexcept
    {
        m_collisionLayers = layers;
    }

    float RigidBodyComponent::GetMass() const noexcept
    {
        return m_mass;
    }

    void RigidBodyComponent::SetMass(float mass)
    {
        if (!std::isfinite(mass) || mass <= 0.0f)
        {
            throw std::invalid_argument("Rigid body mass must be finite and positive.");
        }
        m_mass = mass;
    }
}
