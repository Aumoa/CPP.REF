#include "ObjectReferencer.h"
#include <exception>
#include <stdexcept>

namespace libe
{
    ObjectReferencer::ObjectReferencer(Object& object) noexcept
        : m_object(&object)
    {
        object.m_referencer = this;
    }

    std::size_t ObjectReferencer::GetStrongCount() const noexcept
    {
        CheckThread();
        return m_strongCount;
    }

    std::size_t ObjectReferencer::GetWeakCount() const noexcept
    {
        CheckThread();
        return m_weakCount;
    }

    void ObjectReferencer::AddStrong() noexcept
    {
        CheckThread();
        // Copying an invalid strong handle retains its control block, not its object.
        ++m_strongCount;
        NotifyLifetime();
    }

    bool ObjectReferencer::TryAddStrong() noexcept
    {
        CheckThread();
        if (!m_isAlive)
        {
            return false;
        }

        ++m_strongCount;
        NotifyLifetime();
        return true;
    }

    void ObjectReferencer::ReleaseStrong() noexcept
    {
        CheckThread();
        check(m_strongCount != 0);
        if (--m_strongCount == 0)
        {
            Invalidate();
        }

        NotifyLifetime();

        DestroyUnborrowed();
        DeleteIfUnused();
    }

    void ObjectReferencer::AddWeak() noexcept
    {
        CheckThread();
        ++m_weakCount;
    }

    void ObjectReferencer::ReleaseWeak() noexcept
    {
        CheckThread();
        check(m_weakCount != 0);
        --m_weakCount;
        DeleteIfUnused();
    }

    void ObjectReferencer::ThrowDestroyed()
    {
        throw std::runtime_error("Cannot access a destroyed Object.");
    }

    void ObjectReferencer::FinishBorrow() noexcept
    {
        DestroyUnborrowed();
        DeleteIfUnused();
    }

    bool ObjectReferencer::Destroy() noexcept
    {
        CheckThread();
        const bool wasAlive = m_isAlive;
        Invalidate();
        DestroyUnborrowed();
        DeleteIfUnused();
        return wasAlive;
    }

    void ObjectReferencer::Invalidate() noexcept
    {
        if (!m_isAlive)
        {
            return;
        }

        check(m_object != nullptr);
        m_isAlive = false;
        NotifyLifetime();
        // OnDestroy may release the owning registry entry or recursively Destroy.
        // Keep both object and block alive through notification.
        m_isDeleting = true;
        m_object->OnDestroy();
        m_isDeleting = false;
    }

    void ObjectReferencer::DestroyUnborrowed() noexcept
    {
        if (!m_isAlive && m_object != nullptr && m_borrowCount == 0 && !m_isDeleting)
        {
            // Destructors can release other handles to this block. Keep it pinned
            // until every derived/base/member destructor has returned.
            m_isDeleting = true;
            Object* const object = m_object;
            m_object = nullptr;
            object->m_referencer = nullptr;
            delete object;
            m_isDeleting = false;
        }
    }

    void ObjectReferencer::ObjectDestroyed() noexcept
    {
        CheckThread();
        // External deletion cannot honor an active-call borrow contract.
        if (m_borrowCount != 0)
        {
            std::terminate();
        }

        m_isAlive = false;
        m_object = nullptr;
        DeleteIfUnused();
    }

    void ObjectReferencer::DeleteIfUnused() noexcept
    {
        if (m_object == nullptr && m_strongCount == 0 && m_weakCount == 0 &&
            m_borrowCount == 0 && !m_isDeleting)
        {
            delete this;
        }
    }
}
