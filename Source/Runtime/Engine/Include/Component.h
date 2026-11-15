#pragma once

#include <ComponentHandle.h>
#include <Object.h>

namespace libe
{
    class Actor;

    class Component : public Object
    {
    public:
        ~Component() noexcept override;

        // Tick is disabled by default and receives elapsed seconds.
        virtual void Tick(float deltaTime);
        bool IsTickEnabled() const noexcept;
        void SetTickEnabled(bool enabled) noexcept;
        Actor* GetOwner() noexcept;
        const Actor* GetOwner() const noexcept;
        ComponentHandle GetHandle() const noexcept;

    protected:
        Component() noexcept;

    private:
        bool m_isTickEnabled = false;
        friend class Actor;
        Actor* m_owner = nullptr;
        ComponentHandle m_handle;
    };
}
