#pragma once

#include "Component.h"
#include "NumericsArchive.h"
#include "BoxColliderComponent.generated.h"

namespace libe
{
    LIBECLASS()
    class BoxColliderComponent final : public Component
    {
        GENERATED_BODY()

    public:
        // Full local side lengths, multiplied by the actor's scale.
        LIBEFUNCTION(Property)
        Vector3f GetSize() const noexcept;

        LIBEFUNCTION(Property)
        void SetSize(const Vector3f& size);

    private:
        LIBEPROPERTY()
        Vector3f m_size = Vector3f(1.0f, 1.0f, 1.0f);
    };
}
