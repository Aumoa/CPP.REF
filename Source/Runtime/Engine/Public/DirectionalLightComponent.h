#pragma once

#include "Component.h"
#include "Vector.h"
#include "DirectionalLightComponent.generated.h"

namespace libe
{
    LIBECLASS()
    class DirectionalLightComponent : public Component
    {
        GENERATED_BODY()

    public:
        // Linear RGB in [0, 1]. Intensity is nonnegative.
        LIBEFUNCTION(Property)
        Vector3f GetColor() const noexcept;
        LIBEFUNCTION(Property)
        void SetColor(const Vector3f& color);

        LIBEFUNCTION(Property)
        float GetIntensity() const noexcept;
        LIBEFUNCTION(Property)
        void SetIntensity(float intensity);

    private:
        Vector3f m_color = Vector3f(1.0f, 1.0f, 1.0f);
        float m_intensity = 1.0f;
    };
}
