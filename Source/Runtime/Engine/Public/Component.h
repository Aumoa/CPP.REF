#pragma once

#include "GameViewport.h"
#include "NativeGameApi.h"

#include "Object.h"
#include "ReflectionMacros.h"
#include <cstdint>
#include "Component.generated.h"

namespace libe
{
    class Actor;

#if PLATFORM_WINDOWS && defined(LIBE_NATIVE_GAME_HOST)
#pragma warning(push)
#pragma warning(disable: 4251 4275)
#endif
    LIBECLASS()
    class LIBE_GAME_API Component : public Object
    {
        GENERATED_BODY()

    public:
        LIBEFUNCTION(Property)
        SharedPtr<GameViewport> GetGameViewport() noexcept;

        virtual ~Component() noexcept override;

        // Tick is disabled by default and receives elapsed seconds.
        LIBEFUNCTION()
        virtual void Tick(float deltaTime);
        LIBEFUNCTION(Property)
        bool IsTickEnabled() const noexcept;

        LIBEFUNCTION(Property)
        void SetTickEnabled(bool enabled) noexcept;

        // Borrowed attachment metadata; IsAttached also accounts for logical invalidation.
        Actor* GetOwner() noexcept;
        const Actor* GetOwner() const noexcept;
        bool IsAttached() const noexcept;

    protected:
        Component() noexcept;

    private:
        virtual void OnDestroy() noexcept final;
        LIBEPROPERTY()
        bool m_isTickEnabled = false;
        friend class Actor;
        Actor* m_owner = nullptr;
        uint32_t m_ownerIndex = 0;
    };
#if PLATFORM_WINDOWS && defined(LIBE_NATIVE_GAME_HOST)
#pragma warning(pop)
#endif
}
