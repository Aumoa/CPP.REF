#include "DirectionalLightComponent.h"
#include <cmath>
#include <stdexcept>

namespace libe
{
    Vector3f DirectionalLightComponent::GetColor() const noexcept
    {
        return m_color;
    }

    void DirectionalLightComponent::SetColor(const Vector3f& color)
    {
        for (const auto channel : color.Values)
        {
            if (!(channel >= 0.0f && channel <= 1.0f))
            {
                throw std::invalid_argument("Directional light color must be in [0, 1].");
            }
        }
        m_color = color;
    }

    float DirectionalLightComponent::GetIntensity() const noexcept
    {
        return m_intensity;
    }

    void DirectionalLightComponent::SetIntensity(float intensity)
    {
        if (!std::isfinite(intensity) || intensity < 0.0f)
        {
            throw std::invalid_argument("Directional light intensity must be finite and nonnegative.");
        }
        m_intensity = intensity;
    }
}
