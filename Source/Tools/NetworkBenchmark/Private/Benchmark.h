#pragma once

#include "UdpSession.h"
#include <array>
#include <chrono>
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

    void RunClients(Load load, uint16_t port);
    void RunServer(Load load, size_t ticks, size_t budget, bool quantized);
}
