#include "DebugCameraMovementComponent.h"
#include "Actor.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace libe
{
    void DebugCameraMovementComponent::SetInput(const KeyboardState& keyboard) noexcept
    {
        const auto axis = [&](Key positive, Key negative)
        {
            return static_cast<float>(keyboard.IsDown(positive)) - static_cast<float>(keyboard.IsDown(negative));
        };
        m_direction = Vector3F(axis(Key::D, Key::A), axis(Key::E, Key::Q), axis(Key::S, Key::W));
        m_yawInput = axis(Key::Left, Key::Right);
        m_pitchInput = axis(Key::Up, Key::Down);
        SetTickEnabled(m_direction != Vector3F() || m_yawInput != 0.0f || m_pitchInput != 0.0f);
    }

    void DebugCameraMovementComponent::Tick(float deltaTime)
    {
        auto* owner = GetOwner();
        if (owner == nullptr || !owner->IsComponentAlive(GetHandle()))
        {
            throw std::logic_error("A live attached debug camera movement component is required.");
        }

        if (!std::isfinite(deltaTime) || deltaTime < 0.0f)
        {
            throw std::invalid_argument("Movement delta time must be finite and nonnegative.");
        }

        constexpr float kSpeed = 2.0f;
        constexpr float kTurnSpeed = std::numbers::pi_v<float> / 2.0f;
        constexpr float kPitchLimit = std::numbers::pi_v<float> * 0.49f;
        auto& transform = owner->GetTransform();
        const float pitch = std::clamp(m_pitchRadians + m_pitchInput * kTurnSpeed * deltaTime,
            -kPitchLimit, kPitchLimit);
        const auto yaw = QuaternionF::FromAxisAngle(Vector3F(0.0f, 1.0f, 0.0f),
            m_yawInput * kTurnSpeed * deltaTime);
        const auto pitchRotation = QuaternionF::FromAxisAngle(Vector3F(1.0f, 0.0f, 0.0f), pitch - m_pitchRadians);
        transform.Rotation = (yaw * transform.Rotation * pitchRotation).Normalized();
        m_pitchRadians = pitch;

        if (m_direction != Vector3F())
        {
            MoveWorld(transform.Rotation.RotateVector(m_direction.Normalized()) * (kSpeed * deltaTime));
        }
    }
}
