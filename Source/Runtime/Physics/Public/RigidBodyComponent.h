#pragma once

#include "Component.h"
#include "RigidBodyComponent.generated.h"

namespace libe
{
    LIBECLASS()
    class RigidBodyComponent final : public Component
    {
        GENERATED_BODY()

    public:
        LIBEFUNCTION(Property)
        float GetMass() const noexcept;

        LIBEFUNCTION(Property)
        void SetMass(float mass);

    private:
        LIBEPROPERTY()
        float m_mass = 1.0f;
    };
}
