#pragma once

#include "Component.h"
#include "Vector.h"
#include "NumericsArchive.h"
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
        LIBEPROPERTY()
        Vector3f m_color = Vector3f(1.0f, 1.0f, 1.0f);
        LIBEPROPERTY()
        float m_intensity = 1.0f;
    };
}
