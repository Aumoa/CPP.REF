#include "ReplicaClock.h"
#include <cmath>

namespace libe::network
{
    namespace
    {
        using namespace std::chrono;
        using Result = NetworkObjectResult;
        constexpr uint8_t kRequest = 6;
        constexpr auto kProbeInterval = 1s;
        constexpr auto kProbeTimeout = 2s;

        struct TimeMessage
        {
            static constexpr uint16_t kMessageId = kNetworkObjectMessageId;
            static constexpr bool kReliable = false;

            uint8_t Action = kRequest;
            uint32_t Sequence = 0;
            int64_t ServerMs = 0;

            void Serialize(Archive& archive)
            {
                archive << Action << Sequence << ServerMs;
            }
        };

        using Messages = UdpMessages<TimeMessage>;

        milliseconds LocalTime(steady_clock::time_point now) noexcept
        {
            return duration_cast<milliseconds>(now.time_since_epoch());
        }

        // Server timestamps come from the wire and can be close to the representation limit.
        milliseconds Advance(milliseconds time, milliseconds elapsed) noexcept
        {
            return std::min(time, milliseconds::max() - elapsed) + elapsed;
        }
    }

    NetworkObjectResult ReplicaClock::Reply(UdpServer& server, const UdpEvent& event, Time serverTime)
    {
        auto result = Result::Rejected;
        (void)Messages::Dispatch(event, [&](UdpConnectionId id, TimeMessage message)
        {
            if (message.Action != kRequest || message.ServerMs != 0 || message.Sequence == 0)
            {
                return;
            }
            message.Action = kReply;
            message.ServerMs = serverTime.count();
            if (!Messages::Send(server, id, message))
            {
                result = Result::Applied;
            }
        });
        return result;
    }

    bool ReplicaClock::Receive(const UdpEvent& event)
    {
        bool valid = false;
        return Messages::Dispatch(event, [&](UdpConnectionId, const TimeMessage& message)
        {
            valid = message.Action == kReply && message.ServerMs >= 0 && message.Sequence != 0;
            if (valid && m_sent && !m_reply && message.Sequence == m_sequence)
            {
                m_reply = Time(message.ServerMs);
            }
        }) && valid;
    }

    std::error_code ReplicaClock::Sync(UdpClient& client, Instant now, std::optional<Time> latest)
    {
        const auto local = LocalTime(now);
        if (latest && (!m_frame || *latest > m_frame->Server))
        {
            ObserveFrame(local, *latest);
        }

        if (m_sent)
        {
            const auto elapsed = local - *m_sent;
            if (elapsed < kProbeTimeout)
            {
                if (!m_reply)
                {
                    return {};
                }

                // Prefer short paths, but refresh periodically even if the route gets slower.
                if (!m_anchor || elapsed <= m_roundTrip || local - m_anchor->Local >= 5s)
                {
                    m_anchor = Point{local, *m_reply};
                    m_roundTrip = elapsed;
                }
            }
            m_sent.reset();
            m_reply.reset();
        }

        if (local < m_nextProbe)
        {
            return {};
        }

        m_nextProbe = local + kProbeInterval;
        if (++m_sequence == 0)
        {
            ++m_sequence;
        }
        const auto error = Messages::Send(client, TimeMessage{.Sequence = m_sequence});
        if (!error)
        {
            m_sent = local;
        }
        return error;
    }

    std::optional<ReplicaClock::Time> ReplicaClock::Estimate(Instant now) const noexcept
    {
        if (!m_anchor)
        {
            return std::nullopt;
        }
        const auto elapsed = std::max(LocalTime(now) - m_anchor->Local, 0ms);
        return Advance(m_anchor->Server, elapsed + m_roundTrip / 2);
    }

    void ReplicaClock::ObserveFrame(Time local, Time latest) noexcept
    {
        if (m_frame)
        {
            const auto interval = latest - m_frame->Server;
            const auto arrival = local - m_frame->Local;
            // Bound the effect of a missed burst or a long pause on the moving averages.
            const double variation = std::abs(static_cast<double>(arrival.count()) -
                static_cast<double>(interval.count()));
            m_intervalMs = std::lerp(m_intervalMs, static_cast<double>(std::min(interval, 250ms).count()), 0.125);
            m_jitterMs = std::lerp(m_jitterMs, std::min(variation, 250.0), 0.125);
        }
        m_frame = Point{local, latest};
    }

    std::optional<ReplicaClock::Time> ReplicaClock::Render(Instant now) noexcept
    {
        if (!m_frame)
        {
            return std::nullopt;
        }
        const auto local = LocalTime(now);
        if (m_playback && local <= m_playback->Local)
        {
            return m_playback->Server;
        }

        const Time buffer(std::lround(std::clamp(2 * (m_intervalMs + m_jitterMs), 30.0, 250.0)));
        const auto projected = Advance(m_frame->Server, std::max(local - m_frame->Local, 0ms));
        auto delivery = projected;
        if (m_anchor)
        {
            // Use the probe timeline between arrivals unless it has drifted out of the buffer.
            const auto expected = Advance(m_anchor->Server, std::max(local - m_anchor->Local, 0ms));
            if (std::chrono::abs(expected - projected) <= buffer)
            {
                delivery = expected;
            }
        }

        auto time = std::clamp(delivery - buffer, 0ms, m_frame->Server);
        if (m_playback)
        {
            // Slew by up to 10% even at sub-10 ms frame intervals. Snap forward after a long gap.
            const auto [previous, played] = *m_playback;
            const auto step = local - previous;
            const auto correction = local / 10 - previous / 10;
            const auto upper = Advance(played, step + correction);
            if (played > 0ms && step <= 250ms && time - upper <= 250ms)
            {
                time = std::clamp(time, Advance(played, step - correction), upper);
            }
            time = std::clamp(time, played, m_frame->Server);
        }

        m_playback = Point{local, time};
        return time;
    }
}
