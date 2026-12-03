#pragma once

#include "ObjectBinding.h"
#include "Threading/Tasks/CancellationToken.h"

namespace libe::bindings
{
    class NativeTask
    {
    public:
        virtual ~NativeTask() = default;
        virtual TaskStatus GetStatus() const = 0;
        virtual void Read(uint32_t* output) const = 0;
    };

    std::weak_ptr<std::atomic<bool>> GetTaskSignals() noexcept;
    void* StoreBindingTask(std::unique_ptr<NativeTask> task);

    template<class T>
    Task<> SignalTaskCompletion(Task<T> task, std::weak_ptr<std::atomic<bool>> signals)
    {
        co_await task.WhenCompleted();
        if (auto signal = signals.lock())
        {
            signal->store(true, std::memory_order_release);
        }
    }

    template<class T, class Encode>
    void* RetainBindingTask(Task<T> task, Encode encode)
    {
        if (!task)
        {
            throw std::invalid_argument("The native binding returned an empty task.");
        }

        class Operation final : public NativeTask
        {
        public:
            Operation(Task<T> task, Encode encode) : m_task(std::move(task)), m_encode(std::move(encode))
            {
            }

            virtual TaskStatus GetStatus() const override
            {
                return m_task.GetStatus();
            }

            virtual void Read(uint32_t* output) const override
            {
                if constexpr (std::is_void_v<T>)
                {
                    m_task.GetResult();
                }
                else
                {
                    m_encode(output, m_task.GetResult());
                }
            }

        private:
            Task<T> m_task;
            Encode m_encode;
        };

        if (!task.IsCompleted())
        {
            (void)SignalTaskCompletion(task, GetTaskSignals());
        }
        return StoreBindingTask(std::make_unique<Operation>(std::move(task), std::move(encode)));
    }

    inline CancellationToken ReadCancellationToken(const uint32_t* words) noexcept
    {
        const auto* source = reinterpret_cast<const CancellationTokenSource*>(ReadBindingValue<uintptr_t>(words));
        return source ? source->GetToken() : CancellationToken();
    }
}
