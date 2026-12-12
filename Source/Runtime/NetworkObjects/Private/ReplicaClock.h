#pragma once

#include "NetworkObjects.h"

namespace libe::network
{
    class ReplicaClock final
    {
        using Time = std::chrono::milliseconds;
        using Instant = std::chrono::steady_clock::time_point;

    public:
        static constexpr uint8_t kReply = 7;
        static NetworkObjectResult Reply(UdpServer& server, const UdpEvent& event, Time serverTime);
        bool Receive(const UdpEvent& event);
        std::error_code Sync(UdpClient& client, Instant now, std::optional<Time> latest);
        std::optional<Time> Estimate(Instant now) const noexcept;
        std::optional<Time> Render(Instant now) noexcept;

    private:
        struct Point
        {
            Time Local;
            Time Server;
        };

        void ObserveFrame(Time local, Time latest) noexcept;

        uint32_t m_sequence = 0;
        Time m_nextProbe = Time::min();
        std::optional<Time> m_sent;
        std::optional<Time> m_reply;
        std::optional<Point> m_anchor;
        Time m_roundTrip{};
        std::optional<Point> m_frame;
        double m_intervalMs = 50;
        double m_jitterMs = 0;
        std::optional<Point> m_playback;
    };
}
