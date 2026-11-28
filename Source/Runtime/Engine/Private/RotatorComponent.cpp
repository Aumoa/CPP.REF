#include "RotatorComponent.h"
#include "Actor.h"
#include <numbers>

namespace libe
{
    RotatorComponent::RotatorComponent() noexcept
    {
        SetTickEnabled(true);
    }

    void RotatorComponent::Tick(float deltaTime)
    {
        if (auto* owner = GetOwner())
        {
            constexpr float kRadiansPerSecond = std::numbers::pi_v<float> / 2.0f;
            const auto step = Quaternionf::FromAxisAngle(Vector3f(0.0f, 1.0f, 0.0f), deltaTime * kRadiansPerSecond);
            auto& rotation = owner->GetTransform().Rotation;
            rotation = (step * rotation).Normalized();
        }
    }
}
