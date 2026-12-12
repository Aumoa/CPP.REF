#pragma once

#include "UdpSocket.h"
#include <chrono>

namespace libe
{
    // Rates are probabilities in [0, 1]. Jitter varies Delay by up to +/- Jitter.
    struct UdpLinkOptions
    {
        std::chrono::milliseconds Delay{0};
        std::chrono::milliseconds Jitter{0};
        float LossRate = 0;
        float DuplicateRate = 0;
        // Give later packets a chance to overtake a selected packet.
        float ReorderRate = 0;
        std::chrono::milliseconds ReorderDelay{50};
    };

    struct UdpSimulationOptions
    {
        UdpLinkOptions ClientToServer = {};
        UdpLinkOptions ServerToClient = {};
        uint32_t Seed = 1;
    };

    struct UdpLinkStats
    {
        uint64_t Received = 0;
        uint64_t Lost = 0;
        uint64_t Duplicated = 0;
        uint64_t ExtraDelayed = 0;
        uint64_t QueueDrops = 0;
        uint64_t Forwarded = 0;
        size_t Pending = 0;
    };

    struct UdpSimulationStats
    {
        UdpLinkStats ClientToServer;
        UdpLinkStats ServerToClient;
    };

    // One caller-driven loopback relay per client. Both endpoints must already be bound to 127.0.0.1.
    class UdpSimulator final
    {
    public:
        LIBE_GAME_API UdpSimulator(Ipv4Endpoint client, Ipv4Endpoint server, UdpSimulationOptions options = {});
        LIBE_GAME_API ~UdpSimulator() noexcept;
        UdpSimulator(const UdpSimulator&) = delete;
        UdpSimulator& operator=(const UdpSimulator&) = delete;

        [[nodiscard]] LIBE_GAME_API Ipv4Endpoint GetLocalEndpoint() const noexcept;
        [[nodiscard]] LIBE_GAME_API UdpSimulationStats GetStats() const noexcept;
        [[nodiscard]] LIBE_GAME_API std::error_code Tick(
            std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());

    private:
        struct State;
        std::unique_ptr<State> m_state;
    };
}
