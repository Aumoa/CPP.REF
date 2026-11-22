#pragma once

#include "ComponentHandle.h"
#include "Object.h"
#include "ReflectionMacros.h"
#include "Component.generated.h"

namespace libe
{
    class Actor;

    LIBECLASS()
    class Component : public Object
    {
        LIBEGBODY()

    public:
        virtual ~Component() noexcept override;

        // Tick is disabled by default and receives elapsed seconds.
        virtual void Tick(float deltaTime);
        LIBEFUNCTION(Property)
        bool IsTickEnabled() const noexcept;

        LIBEFUNCTION(Property)
        void SetTickEnabled(bool enabled) noexcept;
        Actor* GetOwner() noexcept;
        const Actor* GetOwner() const noexcept;
        ComponentHandle GetHandle() const noexcept;

    protected:
        Component() noexcept;

    private:
        virtual void OnDestroy() noexcept final;
        bool m_isTickEnabled = false;
        friend class Actor;
        Actor* m_owner = nullptr;
        ComponentHandle m_handle;
    };
}
