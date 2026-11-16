#pragma once

#include <chrono>

namespace libe
{
    // Monotonic elapsed wall time; delta values are expressed in seconds.
    class FrameTimer final
    {
    public:
        void Reset() noexcept
        {
            m_previous = Clock::now();
        }

        float Advance() noexcept
        {
            const auto now = Clock::now();
            const std::chrono::duration<float> elapsed = now - m_previous;
            m_previous = now;
            return elapsed.count();
        }

    private:
        using Clock = std::chrono::steady_clock;
        Clock::time_point m_previous = Clock::now();
    };
}
