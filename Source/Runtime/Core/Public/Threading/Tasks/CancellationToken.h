#pragma once

#include "Threading/Tasks/Task.h"
#include <atomic>

namespace libe
{
    class CancellationToken
    {
    public:
        bool CanBeCanceled() const noexcept
        {
            return static_cast<bool>(m_requested);
        }

        bool IsCancellationRequested() const noexcept
        {
            return m_requested && m_requested->load(std::memory_order_relaxed);
        }

        void ThrowIfCancellationRequested() const
        {
            if (IsCancellationRequested())
            {
                throw TaskCanceledException();
            }
        }

    private:
        friend class CancellationTokenSource;
        std::shared_ptr<const std::atomic<bool>> m_requested;
    };

    class CancellationTokenSource
    {
    public:
        CancellationToken GetToken() const noexcept
        {
            CancellationToken token;
            token.m_requested = m_requested;
            return token;
        }

        void Cancel() const noexcept
        {
            m_requested->store(true, std::memory_order_relaxed);
        }

    private:
        std::shared_ptr<std::atomic<bool>> m_requested = std::make_shared<std::atomic<bool>>(false);
    };
}
