#pragma once

#include "NativeGameApi.h"
#include "Component.h"
#include "RigidBodyComponent.generated.h"

namespace libe
{
    LIBE_BEGIN_HOST_API
    LIBECLASS()
    class PHYSICS_API RigidBodyComponent final : public Component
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
    LIBE_END_HOST_API
}
