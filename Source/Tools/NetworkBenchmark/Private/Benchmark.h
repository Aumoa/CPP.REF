#pragma once

#include "UdpSession.h"
#include <array>
#include <chrono>
#include <fstream>
#include <stdexcept>

namespace benchmark
{
    using Clock = std::chrono::steady_clock;
    inline constexpr auto kInterval = std::chrono::ceil<Clock::duration>(std::chrono::duration<double>(1.0 / 30));
    using Input = std::array<std::byte, 16>;

    inline void Check(std::error_code error)
    {
        if (error)
        {
            throw std::system_error(error);
        }
    }

    struct Load
    {
        size_t Clients;
        size_t Actors;
    };

    struct Resources
    {
        uint64_t ResidentBytes;
        size_t Handles;
    };

    Resources SampleResources();

    class ResourceLog
    {
    public:
        explicit ResourceLog(const char* path);
        void Sample(Clock::time_point now, bool final);

    private:
        std::ofstream m_output;
        Clock::time_point m_start = Clock::now();
        Clock::time_point m_next = m_start;
    };

    void RunClients(Load load, uint16_t port, const char* log);
    void RunChurn(Load load, size_t cycles, uint32_t seed);
    void RunServer(Load load, size_t ticks, size_t budget, bool quantized, const char* log);
}
