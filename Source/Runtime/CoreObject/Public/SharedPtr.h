#pragma once

#include "ObjectBorrow.h"
#include <concepts>
#include <memory>
#include <type_traits>
#include <utility>

namespace libe
{
    template<class T>
    class SharedPtr final
    {
    public:
        SharedPtr() noexcept = default;
        SharedPtr(std::nullptr_t) noexcept
        {
        }

        SharedPtr(const SharedPtr& other) noexcept
            : m_referencer(other.m_referencer)
            , m_pointer(other.m_pointer)
        {
            Retain();
        }

        template<class Other> requires std::convertible_to<Other*, T*>
        SharedPtr(const SharedPtr<Other>& other) noexcept
            : m_referencer(other.m_referencer)
            , m_pointer(other.Get())
        {
            Retain();
        }

        SharedPtr(SharedPtr&& other) noexcept
            : m_referencer(std::exchange(other.m_referencer, nullptr))
            , m_pointer(std::exchange(other.m_pointer, nullptr))
        {
            CheckThread();
        }

        template<class Other> requires std::convertible_to<Other*, T*>
        SharedPtr(SharedPtr<Other>&& other) noexcept
            : m_referencer(other.m_referencer)
            , m_pointer(other.Get())
        {
            other.m_referencer = nullptr;
            other.m_pointer = nullptr;
        }

        template<class Other> requires std::convertible_to<Other*, T*>
        SharedPtr(const SharedRef<Other>& other) noexcept;

        SharedPtr& operator=(SharedPtr other) noexcept
        {
            Swap(other);
            return *this;
        }

        ~SharedPtr() noexcept
        {
            Reset();
        }

        void Reset() noexcept
        {
            ObjectReferencer* const referencer = std::exchange(m_referencer, nullptr);
            m_pointer = nullptr;
            if (referencer != nullptr)
            {
                referencer->ReleaseStrong();
            }
        }

        void Swap(SharedPtr& other) noexcept
        {
            CheckThread();
            other.CheckThread();
            std::swap(m_referencer, other.m_referencer);
            std::swap(m_pointer, other.m_pointer);
        }

        bool IsValid() const noexcept
        {
            return m_referencer != nullptr && m_referencer->IsAlive();
        }

        explicit operator bool() const noexcept
        {
            return IsValid();
        }

        template<class Other>
        bool operator==(const SharedPtr<Other>& other) const noexcept
        {
            CheckThread();
            other.CheckThread();
            return m_referencer == other.m_referencer;
        }

        bool operator==(std::nullptr_t) const noexcept
        {
            return !IsValid();
        }

        // Borrowed pointer: do not retain across a release, Destroy or reentrant call.
        T* Get() const noexcept
        {
            return IsValid() ? m_pointer : nullptr;
        }

        std::size_t GetStrongCount() const noexcept
        {
            return m_referencer != nullptr ? m_referencer->GetStrongCount() : 0;
        }

        template<class Other>
            requires requires(T* pointer)
            {
                dynamic_cast<Other*>(pointer);
            }
        SharedPtr<Other> DynamicCast() const noexcept
        {
            auto* const pointer = dynamic_cast<Other*>(Get());
            if (pointer == nullptr)
            {
                return SharedPtr<Other>();
            }

            m_referencer->AddStrong();
            return SharedPtr<Other>(m_referencer, pointer);
        }

        // Include SharedRef.h when using the nonempty owning view.
        SharedRef<T> AsRef() const;

        ObjectBorrow<T> Borrow() const
        {
            return ObjectBorrow<T>(m_referencer, m_pointer);
        }

        // The proxy pins a whole method call, including reentrant Destroy/Reset.
        ObjectBorrow<T> operator->() const
        {
            return ObjectBorrow<T>(m_referencer, m_pointer);
        }

        // Returned references are borrowed. Use Borrow() for multi-statement work.
        T& operator*() const
        {
            T* const pointer = Get();
            if (pointer == nullptr)
            {
                throw std::runtime_error("Cannot dereference an empty or destroyed Object pointer.");
            }

            return *pointer;
        }

        bool Destroy() const noexcept
        {
            return m_referencer != nullptr && m_referencer->Destroy();
        }

    private:
        template<class Other> friend class SharedPtr;
        template<class Other> friend class WeakPtr;
        template<class Other, class... Arguments>
        friend SharedPtr<Other> MakeShared(Arguments&&... arguments);

        // The caller transfers one already-counted strong reference.
        SharedPtr(ObjectReferencer* referencer, T* pointer) noexcept
            : m_referencer(referencer)
            , m_pointer(pointer)
        {
        }

        void Retain() noexcept
        {
            if (m_referencer != nullptr)
            {
                m_referencer->AddStrong();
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

    template<class T, class... Arguments>
    SharedPtr<T> MakeShared(Arguments&&... arguments)
    {
        static_assert(std::derived_from<T, Object> && std::constructible_from<T, Arguments...>,
            "MakeShared requires a constructible Object subclass.");
        auto object = std::make_unique<T>(std::forward<Arguments>(arguments)...);
        auto* const referencer = new ObjectReferencer(*object);
        T* const pointer = object.release();
        return SharedPtr<T>(referencer, pointer);
    }

    template<class T>
    bool Object::Destroy(const SharedPtr<T>& object) noexcept
    {
        return object.Destroy();
    }
}
