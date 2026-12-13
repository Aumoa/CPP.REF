#pragma once

#include "Component.h"
#include "NumericsArchive.h"
#include "BoxColliderComponent.generated.h"

namespace libe
{
#if PLATFORM_WINDOWS && defined(LIBE_NATIVE_GAME_HOST)
#pragma warning(push)
#pragma warning(disable: 4251)
#endif
    LIBECLASS()
    class LIBE_GAME_API BoxColliderComponent final : public Component
    {
        GENERATED_BODY()

    public:
        // Full local side lengths, multiplied by the actor's scale.
        LIBEFUNCTION(Property)
        Vector3f GetSize() const noexcept;

        LIBEFUNCTION(Property)
        void SetSize(const Vector3f& size);

        uint32_t GetCollisionLayers() const noexcept;

        void SetCollisionLayers(uint32_t layers) noexcept;

    private:
        LIBEPROPERTY()
        Vector3f m_size = Vector3f(1.0f, 1.0f, 1.0f);

        LIBEPROPERTY()
        uint32_t m_collisionLayers = 1;
    };
#if PLATFORM_WINDOWS && defined(LIBE_NATIVE_GAME_HOST)
#pragma warning(pop)
#endif
}
