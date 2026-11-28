#pragma once

#include "Actor.h"
#include "WeakPtr.h"

namespace libe
{
    class EditorSelection final
    {
    public:
        SharedPtr<Actor> GetActor() const noexcept
        {
            return m_actor.Lock();
        }

        void SetActor(const SharedPtr<Actor>& actor) noexcept
        {
            m_actor = actor;
        }

    private:
        WeakPtr<Actor> m_actor;
    };
}
