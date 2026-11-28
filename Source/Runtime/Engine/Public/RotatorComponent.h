#pragma once

#include "Component.h"
#include "RotatorComponent.generated.h"

namespace libe
{
    // Rotates its owner around the world Y axis at 90 degrees per second.
    LIBECLASS()
    class RotatorComponent final : public Component
    {
        GENERATED_BODY()

    public:
        RotatorComponent() noexcept;

        LIBEFUNCTION()
        virtual void Tick(float deltaTime) override;
    };
}
