#pragma once

#include "SharedPtr.h"

namespace libe
{
    // Nonempty strong ownership. Moves preserve the source; Destroy can invalidate all views.
    template<class T>
    class SharedRef final
    {
    public:
        SharedRef() = delete;
        SharedRef(std::nullptr_t) = delete;

        SharedRef(const SharedRef& other) noexcept
            : m_referencer(other.m_referencer)
            , m_pointer(other.m_pointer)
        {
            m_referencer->AddStrong();
        }

        SharedRef(SharedRef&& other) noexcept
            : SharedRef(other)
        {
        }

        template<class Other> requires std::convertible_to<Other*, T*>
        SharedRef(const SharedRef<Other>& other) noexcept
            : m_referencer(other.m_referencer)
            , m_pointer(other.Get())
        {
            m_referencer->AddStrong();
        }

        SharedRef& operator=(SharedRef other) noexcept
        {
            Swap(other);
            return *this;
        }

        ~SharedRef() noexcept
        {
            m_referencer->ReleaseStrong();
        }

        void Swap(SharedRef& other) noexcept
        {
            m_referencer->CheckThread();
            other.m_referencer->CheckThread();
            std::swap(m_referencer, other.m_referencer);
            std::swap(m_pointer, other.m_pointer);
        }

        bool IsValid() const noexcept
        {
            return m_referencer->IsAlive();
        }

        explicit operator bool() const noexcept
        {
            return IsValid();
        }

        template<class Other>
        bool operator==(const SharedRef<Other>& other) const noexcept
        {
            m_referencer->CheckThread();
            other.m_referencer->CheckThread();
            return m_referencer == other.m_referencer;
        }

        template<class Other>
        bool operator==(const SharedPtr<Other>& other) const noexcept
        {
            m_referencer->CheckThread();
            other.CheckThread();
            return m_referencer == other.m_referencer;
        }

        bool operator==(std::nullptr_t) const noexcept
        {
            return !IsValid();
        }

        // Borrowed pointer; nullptr only after explicit destruction.
        T* Get() const noexcept
        {
            return IsValid() ? m_pointer : nullptr;
        }

        std::size_t GetStrongCount() const noexcept
        {
            return m_referencer->GetStrongCount();
        }

        SharedPtr<T> AsPtr() const noexcept
        {
            m_referencer->AddStrong();
            return SharedPtr<T>(m_referencer, m_pointer);
        }

        template<class Other> requires std::convertible_to<T*, Other*>
        operator SharedPtr<Other>() const noexcept
        {
            m_referencer->AddStrong();
            return SharedPtr<Other>(m_referencer, Get());
        }

        ObjectBorrow<T> Borrow() const
        {
            return ObjectBorrow<T>(m_referencer, m_pointer);
        }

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
                throw std::runtime_error("Cannot dereference a destroyed Object reference.");
            }

            return *pointer;
        }

        bool Destroy() const noexcept
        {
            return m_referencer->Destroy();
        }

    private:
        friend class Object;
        template<class Other, class... Arguments>
        friend SharedRef<Other> MakeShared(Arguments&&... arguments);
        template<class Other> friend class SharedPtr;
        template<class Other> friend class SharedRef;
        template<class Other> friend class WeakPtr;
        template<class To, class From>
        friend SharedRef<To> static_pointer_cast(const SharedRef<From>& source) noexcept;
        template<class To, class From>
        friend SharedPtr<To> dynamic_pointer_cast(const SharedRef<From>& source) noexcept;

        // The caller transfers one already-counted strong reference.
        SharedRef(ObjectReferencer* referencer, T* pointer) noexcept
            : m_referencer(referencer)
            , m_pointer(pointer)
        {
        }

        template<class Other>
        SharedRef(const SharedRef<Other>& source, T* pointer) noexcept
            : m_referencer(source.m_referencer)
            , m_pointer(pointer)
        {
            m_referencer->AddStrong();
        }

        ObjectReferencer* m_referencer;
        T* m_pointer;
    };

    template<class T, class... Arguments>
    SharedRef<T> MakeShared(Arguments&&... arguments)
    {
        static_assert(std::derived_from<T, Object> && std::constructible_from<T, Arguments...>,
            "MakeShared requires a constructible Object subclass.");
        auto object = std::make_unique<T>(std::forward<Arguments>(arguments)...);
        auto* const referencer = new ObjectReferencer(*object);
        T* const pointer = object.release();
        return SharedRef<T>(referencer, pointer);
    }

    template<class T>
    SharedRef<Object> CreateObjectInstance()
    {
        if constexpr (std::derived_from<T, Object> && std::is_default_constructible_v<T>)
        {
            return MakeShared<T>();
        }
        else
        {
            throw std::invalid_argument("The native class has no accessible concrete parameterless constructor.");
        }
    }

    template<class T>
    constexpr auto GetObjectInstanceFactory() noexcept -> SharedRef<Object> (*)()
    {
        if constexpr (std::derived_from<T, Object> && std::is_default_constructible_v<T>)
        {
            return &CreateObjectInstance<T>;
        }
        else
        {
            return nullptr;
        }
    }

    template<class T>
    template<class Other> requires std::convertible_to<T*, Other*>
    SharedPtr<T>::operator SharedRef<Other>() const
    {
        if (m_referencer == nullptr || !m_referencer->TryAddStrong()) [[unlikely]]
        {
            throw std::runtime_error("Cannot create a SharedRef from an empty or destroyed Object pointer.");
        }

        return SharedRef<Other>(m_referencer, m_pointer);
    }

    template<class T>
    SharedRef<T> SharedPtr<T>::AsRef() const
    {
        return static_cast<SharedRef<T>>(*this);
    }

    template<class Self>
    SharedRef<Self> Object::AsRef(this Self& self)
    {
        auto* const referencer = static_cast<const Object&>(self).m_referencer;
        if (referencer == nullptr) [[unlikely]]
        {
            throw std::logic_error("AsRef requires completed MakeShared construction.");
        }
        if (!referencer->TryAddStrong()) [[unlikely]]
        {
            ObjectReferencer::ThrowDestroyed();
        }

        return SharedRef<Self>(referencer, std::addressof(self));
    }

    template<class To, class From>
    SharedRef<To> static_pointer_cast(const SharedRef<From>& source) noexcept
    {
        return SharedRef<To>(source, static_cast<To*>(source.Get()));
    }

    // A checked cast can fail, so its result is nullable even when its source is a Ref.
    template<class To, class From>
    SharedPtr<To> dynamic_pointer_cast(const SharedRef<From>& source) noexcept
    {
        auto* const pointer = dynamic_cast<To*>(source.Get());
        if (pointer == nullptr)
        {
            return SharedPtr<To>();
        }

        SharedPtr<To> result(source.m_referencer, pointer);
        result.Retain();
        return result;
    }

    template<class T>
    bool Object::Destroy(const SharedRef<T>& object) noexcept
    {
        return object.Destroy();
    }
}
