#include "Threading/Tasks/TaskScheduler.h"
#include <deque>
#include <thread>
#include <vector>

namespace libe
{
    struct TaskScheduler::State
    {
        std::mutex Mutex;
        std::condition_variable Available;
        std::deque<std::function<void()>> Queue;
        std::vector<std::thread> Workers;
        bool IsStopping = false;

        ~State()
        {
            {
                std::lock_guard lock(Mutex);
                IsStopping = true;
            }
            Available.notify_all();
            for (auto& worker : Workers)
            {
                worker.join();
            }
        }

        void Run()
        {
            for (;;)
            {
                std::function<void()> work;
                {
                    std::unique_lock lock(Mutex);
                    Available.wait(lock, [this]
                    {
                        return IsStopping || !Queue.empty();
                    });
                    if (Queue.empty())
                    {
                        return;
                    }
                    work = std::move(Queue.front());
                    Queue.pop_front();
                }

                work();
            }
        }
    };

    TaskScheduler::TaskScheduler(std::size_t workers) : m_state(std::make_unique<State>())
    {
        if (workers == 0)
        {
            throw std::invalid_argument("A task scheduler needs at least one worker.");
        }

        m_state->Workers.reserve(workers);
        for (std::size_t index = 0; index < workers; ++index)
        {
            m_state->Workers.emplace_back([state = m_state.get()]
            {
                state->Run();
            });
        }
    }

    TaskScheduler::~TaskScheduler() = default;

    void TaskScheduler::Enqueue(std::function<void()> work)
    {
        {
            std::lock_guard lock(m_state->Mutex);
            if (m_state->IsStopping)
            {
                throw std::runtime_error("The task scheduler is stopping.");
            }
            m_state->Queue.push_back(std::move(work));
        }
        m_state->Available.notify_one();
    }
}
