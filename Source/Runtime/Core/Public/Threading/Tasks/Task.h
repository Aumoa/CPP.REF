#pragma once

#include <concepts>
#include <condition_variable>
#include <coroutine>
#include <exception>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace libe
{
    enum class TaskStatus
    {
        Pending,
        Succeeded,
        Faulted,
        Canceled,
    };

    class TaskCanceledException : public std::runtime_error
    {
    public:
        TaskCanceledException() : std::runtime_error("The task was canceled.")
        {
        }
    };

    template<class T = void>
    class Task;

    template<class T = void>
    class TaskCompletionSource;

    namespace task_detail
    {
        struct Continuation
        {
            std::coroutine_handle<> Handle;
            Continuation* Next = nullptr;
        };

        class TaskStateBase
        {
        public:
            TaskStatus GetStatus() const;
            void Wait() const;
            void ObserveResult() const;
            bool Suspend(Continuation& continuation);

            template<class Store>
            bool TryPublish(TaskStatus status, Store&& store)
            {
                Continuation* continuations;
                {
                    std::lock_guard lock(m_mutex);
                    if (m_status != TaskStatus::Pending)
                    {
                        return false;
                    }

                    std::forward<Store>(store)();
                    m_status = status;
                    continuations = std::exchange(m_head, nullptr);
                }

                m_completed.notify_all();
                Resume(continuations);
                return true;
            }

            bool TryComplete(TaskStatus status, std::exception_ptr error = nullptr);

        private:
            static void Resume(Continuation* continuations) noexcept;

            mutable std::mutex m_mutex;
            mutable std::condition_variable m_completed;
            TaskStatus m_status = TaskStatus::Pending;
            std::exception_ptr m_error;
            Continuation* m_head = nullptr;
            Continuation** m_tail = &m_head;
        };

        template<class T>
        struct TaskState : TaskStateBase
        {
            std::optional<T> Value;

            T GetResult() const
            {
                ObserveResult();
                return *Value;
            }
        };

        template<>
        struct TaskState<void> : TaskStateBase
        {
            void GetResult() const
            {
                ObserveResult();
            }
        };

        template<class T>
        struct PromiseBase
        {
            std::shared_ptr<TaskState<T>> State = std::make_shared<TaskState<T>>();
            TaskStatus Status = TaskStatus::Succeeded;
            std::exception_ptr Error;

            std::suspend_never initial_suspend() const noexcept
            {
                return {};
            }

            std::suspend_never final_suspend() const noexcept
            {
                State->TryComplete(Status, std::move(Error));
                return {};
            }

            void unhandled_exception() noexcept
            {
                try
                {
                    throw;
                }
                catch (const TaskCanceledException&)
                {
                    Status = TaskStatus::Canceled;
                }
                catch (...)
                {
                    Status = TaskStatus::Faulted;
                    Error = std::current_exception();
                }
            }
        };

        template<class T>
        struct TaskPromise : PromiseBase<T>
        {
            Task<T> get_return_object() const;

            template<class Value>
            void return_value(Value&& value)
            {
                this->State->Value.emplace(std::forward<Value>(value));
            }
        };

        template<>
        struct TaskPromise<void> : PromiseBase<void>
        {
            Task<void> get_return_object() const;

            void return_void() const noexcept
            {
            }
        };
    }

    template<class T>
    class [[nodiscard]] Task
    {
        static_assert(std::is_void_v<T> || (std::is_object_v<T> && std::copy_constructible<T>),
            "A shared task result must be void or a copyable value.");

        using State = task_detail::TaskState<T>;
        friend class TaskCompletionSource<T>;
        friend struct task_detail::TaskPromise<T>;

        template<bool ReadResult>
        class Awaiter
        {
        public:
            explicit Awaiter(std::shared_ptr<State> state) noexcept : m_state(std::move(state))
            {
            }

            bool await_ready() const
            {
                return m_state->GetStatus() != TaskStatus::Pending;
            }

            bool await_suspend(std::coroutine_handle<> handle)
            {
                // The frame may resume as soon as Suspend publishes this continuation.
                auto state = m_state;
                m_continuation.Handle = handle;
                return state->Suspend(m_continuation);
            }

            auto await_resume() const
            {
                if constexpr (ReadResult)
                {
                    return m_state->GetResult();
                }
            }

        private:
            std::shared_ptr<State> m_state;
            task_detail::Continuation m_continuation;
        };

    public:
        using promise_type = task_detail::TaskPromise<T>;

        explicit operator bool() const noexcept
        {
            return static_cast<bool>(m_state);
        }

        TaskStatus GetStatus() const
        {
            return m_state->GetStatus();
        }

        bool IsCompleted() const
        {
            return GetStatus() != TaskStatus::Pending;
        }

        void Wait() const
        {
            m_state->Wait();
        }

        T GetResult() const
        {
            return m_state->GetResult();
        }

        auto operator co_await() const noexcept
        {
            return Awaiter<true>(m_state);
        }

        // Observe readiness without copying a result or rethrowing its error on the completing thread.
        auto WhenCompleted() const noexcept
        {
            return Awaiter<false>(m_state);
        }

    private:
        explicit Task(std::shared_ptr<State> state) noexcept : m_state(std::move(state))
        {
        }

        std::shared_ptr<State> m_state;
    };

    namespace task_detail
    {
        template<class T>
        Task<T> TaskPromise<T>::get_return_object() const
        {
            return Task<T>(this->State);
        }

        inline Task<void> TaskPromise<void>::get_return_object() const
        {
            return Task<void>(State);
        }
    }
}
