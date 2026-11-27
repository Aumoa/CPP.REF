#pragma once

#include "KeyboardState.h"
#include "MovementComponent.h"
#include "DebugCameraMovementComponent.generated.h"

namespace libe
{
    // Keyboard-controlled free camera. -Z is forward and +Y is up.
    LIBECLASS()
    class DebugCameraMovementComponent final : public MovementComponent
    {
        GENERATED_BODY()

    public:
        void SetInput(const KeyboardState& keyboard) noexcept;
        LIBEFUNCTION()
        virtual void Tick(float deltaTime) override;

    private:
        Vector3f m_direction;
        float m_yawInput = 0.0f;
        float m_pitchInput = 0.0f;
        float m_pitchRadians = 0.0f;
    };
}
