#pragma once

#include "Threading/Tasks/Task.h"

namespace libe
{
    template<class T>
    class TaskCompletionSource
    {
        using State = task_detail::TaskState<T>;

    public:
        TaskCompletionSource() : m_state(std::make_shared<State>())
        {
        }

        TaskCompletionSource(TaskCompletionSource&&) noexcept = default;
        TaskCompletionSource(const TaskCompletionSource&) = delete;
        TaskCompletionSource& operator=(const TaskCompletionSource&) = delete;

        ~TaskCompletionSource()
        {
            if (m_state)
            {
                m_state->TryComplete(TaskStatus::Canceled);
            }
        }

        Task<T> GetTask() const noexcept
        {
            return Task<T>(m_state);
        }

        bool TrySetResult() const requires std::is_void_v<T>
        {
            auto state = m_state;
            return state->TryComplete(TaskStatus::Succeeded);
        }

        template<class... Args>
            requires (!std::is_void_v<T> && std::constructible_from<T, Args...>)
        bool TrySetResult(Args&&... args) const
        {
            auto state = m_state;
            return state->TryPublish(TaskStatus::Succeeded, [&]
            {
                state->Value.emplace(std::forward<Args>(args)...);
            });
        }

        bool TrySetException(std::exception_ptr error) const
        {
            if (!error)
            {
                throw std::invalid_argument("A faulted task requires an exception.");
            }

            auto state = m_state;
            return state->TryComplete(TaskStatus::Faulted, std::move(error));
        }

        bool TrySetCanceled() const
        {
            auto state = m_state;
            return state->TryComplete(TaskStatus::Canceled);
        }

    private:
        std::shared_ptr<State> m_state;
    };
}
