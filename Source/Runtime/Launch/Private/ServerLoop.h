#pragma once

#include "Engine.h"
#include "PlatformProcess.h"
#include <atomic>
#include <chrono>
#include <csignal>
#include <stdexcept>

namespace libe
{
    // Launch owns the process signal handlers for the duration of the server loop.
    class ServerLoop final
    {
        using Clock = std::chrono::steady_clock;
        using Handler = void (*)(int);

    public:
        explicit ServerLoop(uint32_t tickRate)
        {
            if (tickRate == 0)
            {
                throw std::invalid_argument("ServerTickRate must be positive.");
            }
            m_interval = std::chrono::ceil<Clock::duration>(std::chrono::duration<double>(1.0 / tickRate));
            s_stop.clear();
            m_interrupt = std::signal(SIGINT, Stop);
            if (m_interrupt == SIG_ERR)
            {
                throw std::runtime_error("Could not install server interrupt handler.");
            }
            m_terminate = std::signal(SIGTERM, Stop);
            if (m_terminate == SIG_ERR)
            {
                std::signal(SIGINT, m_interrupt);
                throw std::runtime_error("Could not install server termination handler.");
            }
        }

        ServerLoop(const ServerLoop&) = delete;
        ServerLoop& operator=(const ServerLoop&) = delete;

        ~ServerLoop()
        {
            std::signal(SIGTERM, m_terminate);
            std::signal(SIGINT, m_interrupt);
        }

        void Start() noexcept
        {
            m_previous = Clock::now();
        }

        bool Tick(Engine& engine)
        {
            if (engine.IsExitRequested() || s_stop.test())
            {
                return false;
            }

            PlatformProcess::SleepUntil(m_previous + m_interval);
            if (s_stop.test())
            {
                return false;
            }
            const auto now = Clock::now();
            const std::chrono::duration<float> elapsed = now - m_previous;
            m_previous = now;
            engine.Tick(elapsed.count());
            return true;
        }

    private:
        static void Stop(int) noexcept
        {
            s_stop.test_and_set();
        }

        inline static std::atomic_flag s_stop;
        Handler m_interrupt;
        Handler m_terminate;
        Clock::duration m_interval;
        Clock::time_point m_previous;
    };
}
