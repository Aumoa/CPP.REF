#pragma once

#include "Threading/Tasks/TaskCompletionSource.h"
#include <cstddef>
#include <functional>

namespace libe
{
    class TaskScheduler
    {
    public:
        explicit TaskScheduler(std::size_t workers);
        ~TaskScheduler();
        TaskScheduler(const TaskScheduler&) = delete;
        TaskScheduler& operator=(const TaskScheduler&) = delete;

        template<class Function>
        auto Run(Function&& function)
        {
            using Callable = std::decay_t<Function>;
            using Result = std::invoke_result_t<Callable&>;
            auto work = std::make_shared<Work<Callable, Result>>(
                TaskCompletionSource<Result>(), std::forward<Function>(function));
            auto task = work->Completion.GetTask();
            Enqueue([work = std::move(work)]
            {
                work->Execute();
            });
            return task;
        }

    private:
        template<class Callable, class Result>
        struct Work
        {
            TaskCompletionSource<Result> Completion;
            Callable Function;

            void Execute()
            {
                try
                {
                    if constexpr (std::is_void_v<Result>)
                    {
                        std::invoke(Function);
                        Completion.TrySetResult();
                    }
                    else
                    {
                        Completion.TrySetResult(std::invoke(Function));
                    }
                }
                catch (const TaskCanceledException&)
                {
                    Completion.TrySetCanceled();
                }
                catch (...)
                {
                    Completion.TrySetException(std::current_exception());
                }
            }
        };

        void Enqueue(std::function<void()> work);

        struct State;
        std::unique_ptr<State> m_state;
    };
}
