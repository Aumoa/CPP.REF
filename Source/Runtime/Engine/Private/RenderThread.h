#pragma once

#include "WindowRenderer.h"
#include <condition_variable>
#include <exception>
#include <mutex>
#include <optional>
#include <thread>

namespace libe
{
    // One submission may wait while the worker renders any window.
    // Detach a renderer before destroying it or its native window.
    class RenderThread final
    {
    public:
        RenderThread();
        ~RenderThread() noexcept;

        void Submit(WindowRenderer& renderer, RenderFrameData frame);
        void Detach(WindowRenderer& renderer) noexcept;
        void WaitForInputCapacity();

    private:
        void Run() noexcept;
        void WaitForProgress(std::unique_lock<std::mutex>& lock);

        struct Submission
        {
            WindowRenderer* Renderer;
            RenderFrameData Frame;
        };
        std::mutex m_mutex;
        std::condition_variable m_progress;
        std::optional<Submission> m_pending;
        WindowRenderer* m_active = nullptr;
        std::exception_ptr m_failure;
        bool m_isStopping = false;
        bool m_hasStopped = false;
        std::thread m_thread;
    };
}
