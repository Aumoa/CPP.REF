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
        Actor* GetOwner() noexcept;
        const Actor* GetOwner() const noexcept;
        ComponentHandle GetHandle() const noexcept;

    protected:
        Component() noexcept;

    private:
        friend class Actor;
        Actor* m_owner = nullptr;
        ComponentHandle m_handle;
    };
}
