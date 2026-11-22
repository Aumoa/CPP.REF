#pragma once

#include "SharedRef.h"

namespace libe
{
    template<class T>
    class WeakPtr final
    {
    public:
        WeakPtr() noexcept = default;
        WeakPtr(std::nullptr_t) noexcept
        {
        }

        template<class Other> requires std::convertible_to<Other*, T*>
        WeakPtr(const SharedPtr<Other>& other) noexcept
            : m_referencer(other.m_referencer)
            , m_pointer(other.Get())
        {
            Retain();
        }

        template<class Other> requires std::convertible_to<Other*, T*>
        WeakPtr(const SharedRef<Other>& other) noexcept
            : m_referencer(other.m_referencer)
            , m_pointer(other.Get())
        {
            Retain();
        }

        WeakPtr(const WeakPtr& other) noexcept
            : m_referencer(other.m_referencer)
            , m_pointer(other.m_pointer)
        {
            Retain();
        }

        template<class Other> requires std::convertible_to<Other*, T*>
        WeakPtr(const WeakPtr<Other>& other) noexcept
            : m_referencer(other.m_referencer)
            , m_pointer(other.IsExpired() ? nullptr : other.m_pointer)
        {
            Retain();
        }

        WeakPtr(WeakPtr&& other) noexcept
            : m_referencer(std::exchange(other.m_referencer, nullptr))
            , m_pointer(std::exchange(other.m_pointer, nullptr))
        {
            CheckThread();
        }

        template<class Other> requires std::convertible_to<Other*, T*>
        WeakPtr(WeakPtr<Other>&& other) noexcept
            : m_referencer(other.m_referencer)
            , m_pointer(other.IsExpired() ? nullptr : other.m_pointer)
        {
            other.m_referencer = nullptr;
            other.m_pointer = nullptr;
        }

        WeakPtr& operator=(WeakPtr other) noexcept
        {
            Swap(other);
            return *this;
        }

        ~WeakPtr() noexcept
        {
            Reset();
        }

        void Reset() noexcept
        {
            ObjectReferencer* const referencer = std::exchange(m_referencer, nullptr);
            m_pointer = nullptr;
            if (referencer != nullptr)
            {
                referencer->ReleaseWeak();
            }
        }

        void Swap(WeakPtr& other) noexcept
        {
            CheckThread();
            other.CheckThread();
            std::swap(m_referencer, other.m_referencer);
            std::swap(m_pointer, other.m_pointer);
        }

        bool IsExpired() const noexcept
        {
            return m_referencer == nullptr || !m_referencer->IsAlive();
        }

        SharedPtr<T> Lock() const noexcept
        {
            if (m_referencer == nullptr || !m_referencer->TryAddStrong())
            {
                return SharedPtr<T>();
            }

            return SharedPtr<T>(m_referencer, m_pointer);
        }

    private:
        template<class Other> friend class WeakPtr;
        template<class Other> friend class SharedPtr;

        void Retain() noexcept
        {
            if (m_referencer != nullptr)
            {
                m_referencer->AddWeak();
            }
        }

        void CheckThread() const noexcept
        {
            if (m_referencer != nullptr)
            {
                m_referencer->CheckThread();
            }
        }

        ObjectReferencer* m_referencer = nullptr;
        T* m_pointer = nullptr;
    };

    template<class T>
    template<class Other> requires std::convertible_to<Other*, T*>
    SharedPtr<T>::SharedPtr(const WeakPtr<Other>& other)
        : m_referencer(other.m_referencer)
        , m_pointer(nullptr)
    {
        if (m_referencer == nullptr || !m_referencer->TryAddStrong())
        {
            throw std::bad_weak_ptr();
        }

        m_pointer = other.m_pointer;
    }

}
