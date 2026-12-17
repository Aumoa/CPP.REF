#pragma once

#include "RhiGpuProfiler.h"
#include <utility>

namespace libe::detail
{
    // Resource creation and destruction are synchronous, but have no RhiFrame parameter.
    // Only the recording thread borrows the accumulator, never a submitted slot.
    class PreparationCapture final
    {
    public:
        explicit PreparationCapture(RhiRenderPreparation* current) noexcept
            : m_previous(std::exchange(s_current, current))
        {
        }

        ~PreparationCapture() noexcept
        {
            s_current = m_previous;
        }

        PreparationCapture(const PreparationCapture&) = delete;
        PreparationCapture& operator=(const PreparationCapture&) = delete;

        static RhiRenderPreparation* Current() noexcept
        {
            return s_current;
        }

    private:
        inline static thread_local RhiRenderPreparation* s_current = nullptr;
        RhiRenderPreparation* m_previous;
    };

    class PreparationTimer final
    {
    public:
        explicit PreparationTimer(std::optional<double> RhiRenderPreparation::* field) noexcept
            : m_elapsed(PreparationCapture::Current() ? &(PreparationCapture::Current()->*field) : nullptr)
            , m_start(m_elapsed ? RhiFrameTimeline::Now() : 0)
        {
        }

        PreparationTimer(const PreparationTimer&) = delete;
        PreparationTimer& operator=(const PreparationTimer&) = delete;

        ~PreparationTimer() noexcept
        {
            Stop();
        }

        void Stop() noexcept
        {
            if (m_elapsed)
            {
                *m_elapsed = m_elapsed->value_or(0.0) + (RhiFrameTimeline::Now() - m_start) * 1.0e-6;
                m_elapsed = nullptr;
            }
        }

    private:
        std::optional<double>* m_elapsed;
        int64_t m_start;
    };
}
