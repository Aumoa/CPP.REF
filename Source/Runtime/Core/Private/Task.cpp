#include "Threading/Tasks/Task.h"

namespace libe::task_detail
{
    TaskStatus TaskStateBase::GetStatus() const
    {
        std::lock_guard lock(m_mutex);
        return m_status;
    }

    void TaskStateBase::Wait() const
    {
        std::unique_lock lock(m_mutex);
        m_completed.wait(lock, [this]
        {
            return m_status != TaskStatus::Pending;
        });
    }

    void TaskStateBase::ObserveResult() const
    {
        Wait();
        // The status and payload are immutable following completion.
        if (m_error)
        {
            std::rethrow_exception(m_error);
        }
        if (m_status == TaskStatus::Canceled)
        {
            throw TaskCanceledException();
        }
    }

    bool TaskStateBase::Suspend(Continuation& continuation)
    {
        std::lock_guard lock(m_mutex);
        if (m_status != TaskStatus::Pending)
        {
            return false;
        }

        *m_tail = &continuation;
        m_tail = &continuation.Next;
        return true;
    }

    bool TaskStateBase::TryComplete(TaskStatus status, std::exception_ptr error)
    {
        return TryPublish(status, [&]
        {
            m_error = std::move(error);
        });
    }

    void TaskStateBase::Resume(Continuation* continuations) noexcept
    {
        if (!continuations)
        {
            return;
        }

        // Nested completions append to the current drain to keep deep chains off the stack.
        static thread_local Continuation** pendingTail = nullptr;
        auto tail = &continuations->Next;
        while (*tail)
        {
            tail = &(*tail)->Next;
        }
        if (pendingTail)
        {
            *pendingTail = continuations;
            pendingTail = tail;
            return;
        }

        pendingTail = tail;
        while (continuations)
        {
            auto* next = continuations;
            continuations = next->Next;
            if (!continuations)
            {
                pendingTail = &continuations;
            }
            next->Handle.resume();
        }
        pendingTail = nullptr;
    }
}
