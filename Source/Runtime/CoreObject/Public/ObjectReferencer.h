#pragma once

#include "AssertionMacros.h"
#include "NativeGameApi.h"
#include "Object.h"
#include <cstddef>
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

        LIBE_GAME_API std::size_t GetStrongCount() const noexcept;
        LIBE_GAME_API std::size_t GetWeakCount() const noexcept;

        // The caller must retain a handle to this control block across the query.
        bool HasFinishedDestruction() const noexcept
        {
            CheckThread();
            return m_object == nullptr && !m_isDeleting;
        }

    private:
        friend class NativeManagedPeer;
        friend class Object;
        template<class T> friend class SharedPtr;
        template<class T> friend class SharedRef;
        template<class T> friend class WeakPtr;
        template<class T> friend class ObjectBorrow;
        template<class T, class... Arguments>
        friend SharedRef<T> MakeShared(Arguments&&... arguments);

        LIBE_GAME_API explicit ObjectReferencer(Object& object) noexcept;
        ~ObjectReferencer() noexcept = default;

        void CheckThread() const noexcept
        {
            check(m_ownerThread == std::this_thread::get_id());
        }

        LIBE_GAME_API void AddStrong() noexcept;
        LIBE_GAME_API bool TryAddStrong() noexcept;
        LIBE_GAME_API void ReleaseStrong() noexcept;
        LIBE_GAME_API void AddWeak() noexcept;
        LIBE_GAME_API void ReleaseWeak() noexcept;

        void AddBorrow()
        {
            CheckThread();
            if (!m_isAlive) [[unlikely]]
            {
                ThrowDestroyed();
            }

            ++m_borrowCount;
        }

        void ReleaseBorrow() noexcept
        {
            CheckThread();
            check(m_borrowCount != 0);
            if (--m_borrowCount == 0 && !m_isAlive) [[unlikely]]
            {
                FinishBorrow();
            }
        }

        [[noreturn]] LIBE_GAME_API static void ThrowDestroyed();
        LIBE_GAME_API void FinishBorrow() noexcept;
        LIBE_GAME_API bool Destroy() noexcept;
        void Invalidate() noexcept;
        void DestroyUnborrowed() noexcept;
        void ObjectDestroyed() noexcept;
        void DeleteIfUnused() noexcept;

        void NotifyLifetime() noexcept
        {
            if (m_lifetimeObserver != nullptr)
            {
                m_lifetimeObserver(m_lifetimeContext, m_isAlive ? m_strongCount : 0);
            }
        }

        void* m_lifetimeContext = nullptr;
        void (*m_lifetimeObserver)(void*, std::size_t) noexcept = nullptr;

#if PLATFORM_WINDOWS
        void* m_nativeModule = nullptr;
#endif
        Object* m_object;
        std::thread::id m_ownerThread = std::this_thread::get_id();
        std::size_t m_strongCount = 1;
        std::size_t m_weakCount = 0;
        std::size_t m_borrowCount = 0;
        bool m_isAlive = true;
        bool m_isDeleting = false;
    };
}
