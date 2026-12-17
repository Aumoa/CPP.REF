#include "BuildConfig.h"
#if !LIBE_SERVER
#include "RenderThread.h"
#include "PlatformDefines.h"
#include <chrono>
#include <utility>

namespace libe
{
    RenderThread::RenderThread()
        : m_thread(&RenderThread::Run, this)
    {
    }

    RenderThread::~RenderThread() noexcept
    {
        std::unique_lock lock(m_mutex);
        m_isStopping = true;
        m_pending.reset();
        m_progress.notify_all();
        while (!m_hasStopped)
        {
            WaitForProgress(lock);
        }
        lock.unlock();
        m_thread.join();
    }

    void RenderThread::Submit(WindowRenderer& renderer, RenderFrameData frame)
    {
        frame.Timeline.HandoffStart = RhiFrameTimeline::Now();
        std::unique_lock lock(m_mutex);
        while (m_pending && !m_failure)
        {
            WaitForProgress(lock);
        }
        if (m_failure)
        {
            std::rethrow_exception(m_failure);
        }

        frame.Timeline.HandoffEnd = RhiFrameTimeline::Now();
        m_pending.emplace(Submission
        {
            &renderer,
            std::move(frame),
        });
        m_progress.notify_all();
    }

    void RenderThread::Detach(WindowRenderer& renderer) noexcept
    {
        std::unique_lock lock(m_mutex);
        if (m_pending && m_pending->Renderer == &renderer)
        {
            m_pending.reset();
        }
        while (m_active == &renderer)
        {
            WaitForProgress(lock);
        }
    }

    void RenderThread::WaitForInputCapacity()
    {
        std::unique_lock lock(m_mutex);
#if PLATFORM_WINDOWS
        // Sample input after backpressure instead of letting a captured frame
        // age behind both the active renderer and a full handoff queue.
        while (m_pending && m_active && !m_failure)
        {
            WaitForProgress(lock);
        }
#endif
        if (m_failure)
        {
            std::rethrow_exception(m_failure);
        }
    }

    void RenderThread::WaitForProgress(std::unique_lock<std::mutex>& lock)
    {
#if PLATFORM_WINDOWS
        // DXGI can send synchronous messages to the window owner during Present/resize.
        if (m_progress.wait_for(lock, std::chrono::milliseconds(2)) == std::cv_status::timeout)
        {
            lock.unlock();
            PlatformApplication::DispatchSentWindowMessages();
            lock.lock();
        }
#else
        m_progress.wait(lock);
#endif
    }

    void RenderThread::Run() noexcept
    {
        std::unique_lock lock(m_mutex);
        while (!m_isStopping)
        {
            m_progress.wait(lock, [&]
            {
                return m_pending.has_value() || m_isStopping;
            });
            if (m_isStopping)
            {
                break;
            }

            {
                auto frame = std::move(*m_pending);
                // Timestamp dequeue under the lock, before the next handoff can
                // race ahead of the awakened worker on a busy system.
                frame.Frame.Timeline.RenderStart = RhiFrameTimeline::Now();
                m_active = frame.Renderer;
                m_pending.reset();
                lock.unlock();
                m_progress.notify_all();
                try
                {
                    frame.Renderer->Render(frame.Frame);
                }
                catch (...)
                {
                    lock.lock();
                    m_failure = std::current_exception();
                    m_pending.reset();
                    lock.unlock();
                }
            }
            lock.lock();
            m_active = nullptr;
            m_progress.notify_all();
            if (m_failure)
            {
                break;
            }
        }
        m_hasStopped = true;
        m_progress.notify_all();
    }
}
#endif
