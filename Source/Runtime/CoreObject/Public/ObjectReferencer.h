#pragma once

#include "Object.h"
#include <cstddef>
#include <exception>
#include <limits>
#include <thread>

namespace libe
{
    template<class T> class WeakPtr;
    template<class T> class ObjectBorrow;

    // Owner-thread control block. Strong/weak handles and active calls retain it.
    class ObjectReferencer final
    {
    public:
        ObjectReferencer(const ObjectReferencer&) = delete;
        ObjectReferencer& operator=(const ObjectReferencer&) = delete;

        bool IsAlive() const noexcept
        {
            CheckThread();
            return m_isAlive;
        }

        std::size_t GetStrongCount() const noexcept;
        std::size_t GetWeakCount() const noexcept;

    private:
        friend class Object;
        template<class T> friend class SharedPtr;
        template<class T> friend class WeakPtr;
        template<class T> friend class ObjectBorrow;
        template<class T, class... Arguments>
        friend SharedPtr<T> MakeShared(Arguments&&... arguments);

        explicit ObjectReferencer(Object& object) noexcept;
        ~ObjectReferencer() noexcept = default;

        void CheckThread() const noexcept
        {
#ifndef NDEBUG
            if (m_ownerThread != std::this_thread::get_id())
            {
                std::terminate();
            }
#endif
        }

        void AddStrong() noexcept;
        bool TryAddStrong() noexcept;
        void ReleaseStrong() noexcept;
        void AddWeak() noexcept;
        void ReleaseWeak() noexcept;

        void AddBorrow()
        {
            CheckThread();
            if (!m_isAlive) [[unlikely]]
            {
                ThrowDestroyed();
            }
            if (m_borrowCount == std::numeric_limits<std::size_t>::max()) [[unlikely]]
            {
                std::terminate();
            }

            ++m_borrowCount;
        }

        void ReleaseBorrow() noexcept
        {
            CheckThread();
            if (--m_borrowCount == 0 && !m_isAlive) [[unlikely]]
            {
                FinishBorrow();
            }
        }

        [[noreturn]] static void ThrowDestroyed();
        void FinishBorrow() noexcept;
        bool Destroy() noexcept;
        void Invalidate() noexcept;
        void DestroyUnborrowed() noexcept;
        void ObjectDestroyed() noexcept;
        void DeleteIfUnused() noexcept;

        Object* m_object;
        std::thread::id m_ownerThread = std::this_thread::get_id();
        std::size_t m_strongCount = 1;
        std::size_t m_weakCount = 0;
        std::size_t m_borrowCount = 0;
        bool m_isAlive = true;
        bool m_isDeleting = false;
    };
}
