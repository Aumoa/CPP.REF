#pragma once

#include "ObjectReferencer.h"
#include <stdexcept>
#include <utility>

namespace libe
{
    // A physical-lifetime pin for a call already in progress. Logical destruction
    // blocks new borrows, while an existing borrow may finish using the object.
    template<class T>
    class ObjectBorrow final
    {
    public:
        ObjectBorrow(const ObjectBorrow&) = delete;
        ObjectBorrow& operator=(const ObjectBorrow&) = delete;

        ObjectBorrow(ObjectBorrow&& other) noexcept
            : m_referencer(std::exchange(other.m_referencer, nullptr))
            , m_pointer(std::exchange(other.m_pointer, nullptr))
        {
            CheckThread();
        }

        ObjectBorrow& operator=(ObjectBorrow&& other) noexcept
        {
            if (this != &other)
            {
                other.CheckThread();
                // Releasing the old pin may destroy an object containing other.
                ObjectReferencer* const referencer = std::exchange(other.m_referencer, nullptr);
                T* const pointer = std::exchange(other.m_pointer, nullptr);
                Reset();
                m_referencer = referencer;
                m_pointer = pointer;
            }

            return *this;
        }

        ~ObjectBorrow() noexcept
        {
            if (m_referencer != nullptr)
            {
                m_referencer->ReleaseBorrow();
            }
        }

        T* operator->() const
        {
            CheckThread();
            if (m_pointer == nullptr) [[unlikely]]
            {
                throw std::runtime_error("Cannot access an empty Object borrow.");
            }

            return m_pointer;
        }

        T& operator*() const
        {
            return *operator->();
        }

    private:
        friend class Object;
        template<class Other> friend class SharedPtr;
        template<class Other> friend class SharedRef;

        ObjectBorrow(ObjectReferencer* referencer, T* pointer)
            : m_referencer(referencer)
            , m_pointer(pointer)
        {
            if (referencer == nullptr) [[unlikely]]
            {
                throw std::runtime_error("Cannot access an empty Object pointer.");
            }

            referencer->AddBorrow();
        }

        void CheckThread() const noexcept
        {
            if (m_referencer != nullptr)
            {
                m_referencer->CheckThread();
            }
        }

        void Reset() noexcept
        {
            ObjectReferencer* const referencer = std::exchange(m_referencer, nullptr);
            m_pointer = nullptr;
            if (referencer != nullptr)
            {
                referencer->ReleaseBorrow();
            }
        }

        ObjectReferencer* m_referencer;
        T* m_pointer;
    };
}
