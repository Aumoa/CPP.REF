#include "RhiGpuProfiler.h"

namespace libe
{
    void RhiGpuProfiler::SetEnabled(bool enabled)
    {
        std::lock_guard lock(m_mutex);
        if (enabled && !m_enabled.load(std::memory_order_relaxed))
        {
            m_enabledSince = RhiFrameTimeline::Now();
            m_latest = {};
        }
        m_enabled.store(enabled, std::memory_order_release);
    }

    bool RhiGpuProfiler::IsEnabled() const noexcept
    {
        return m_enabled.load(std::memory_order_acquire);
    }

    RhiGpuTimings RhiGpuProfiler::Read() const
    {
        std::lock_guard lock(m_mutex);
        return m_latest;
    }

    void RhiGpuProfiler::Publish(RhiGpuTimings timings)
    {
        std::lock_guard lock(m_mutex);
        // A previous capture can finish after the profiler was closed and reopened.
        if (m_enabled.load(std::memory_order_relaxed) &&
            (!timings.Timeline.EncodeStart || timings.Timeline.EncodeStart >= m_enabledSince))
        {
            timings.SampleNumber = m_latest.SampleNumber + 1;
            m_latest = timings;
        }
    }
}
