#pragma once

#include "SharedPtr.h"

namespace libe
{
    // Nonempty strong ownership. Explicit Destroy may still invalidate the object.
    // Construct through SharedPtr::AsRef; moving preserves the source ownership.
    template<class T>
    class SharedRef final
    {
    public:
        SharedRef() = delete;
        SharedRef(std::nullptr_t) = delete;

        SharedRef(const SharedRef&) noexcept = default;

        SharedRef(SharedRef&& other) noexcept
            : m_pointer(other.m_pointer)
        {
        }

        template<class Other> requires std::convertible_to<Other*, T*>
        SharedRef(const SharedRef<Other>& other) noexcept
            : m_pointer(other.m_pointer)
        {
        }

        SharedRef& operator=(SharedRef other) noexcept
        {
            Swap(other);
            return *this;
        }

        ~SharedRef() noexcept = default;

        void Swap(SharedRef& other) noexcept
        {
            m_pointer.Swap(other.m_pointer);
        }

        bool IsValid() const noexcept
        {
            return m_pointer.IsValid();
        }

        explicit operator bool() const noexcept
        {
            return IsValid();
        }

        // Borrowed pointer; nullptr only after explicit destruction.
        T* Get() const noexcept
        {
            return m_pointer.Get();
        }

        std::size_t GetStrongCount() const noexcept
        {
            return m_pointer.GetStrongCount();
        }

        ObjectBorrow<T> Borrow() const
        {
            return m_pointer.Borrow();
        }

        ObjectBorrow<T> operator->() const
        {
            return m_pointer.operator->();
        }

        // Returned references are borrowed. Use Borrow() for multi-statement work.
        T& operator*() const
        {
            return *m_pointer;
        }

        bool Destroy() const noexcept
        {
            return m_pointer.Destroy();
        }

    private:
        template<class Other> friend class SharedPtr;
        template<class Other> friend class SharedRef;
        template<class Other> friend class WeakPtr;

        // AsRef has already established a live reference on the owner thread.
        explicit SharedRef(const SharedPtr<T>& pointer) noexcept
            : m_pointer(pointer)
        {
        }

        SharedPtr<T> m_pointer;
    };

    template<class T>
    SharedRef<T> SharedPtr<T>::AsRef() const
    {
        if (!IsValid()) [[unlikely]]
        {
            throw std::runtime_error("Cannot create a SharedRef from an empty or destroyed Object pointer.");
        }

        return SharedRef<T>(*this);
    }

    template<class T>
    template<class Other> requires std::convertible_to<Other*, T*>
    SharedPtr<T>::SharedPtr(const SharedRef<Other>& other) noexcept
        : SharedPtr(other.m_pointer)
    {
    }

    template<class T>
    bool Object::Destroy(const SharedRef<T>& object) noexcept
    {
        return object.Destroy();
    }
}
