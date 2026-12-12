#pragma once

#include "UdpSession.h"
#include <algorithm>

namespace libe::udp
{
    // One ordered stream in each direction. Allocate storage only when used.
    class UdpReliableStream
    {
        using TimePoint = std::chrono::steady_clock::time_point;
        using Payload = std::vector<std::byte>;
        static constexpr size_t kWindow = UdpSessionOptions::kReliableWindow;

        struct Pending
        {
            Payload Bytes;
            std::optional<TimePoint> FirstAttempt = {};
            TimePoint LastAttempt = {};
            bool WasSent = false;
            bool Acknowledged = false;
        };

        uint64_t m_sendBase = 0;
        std::vector<Pending> m_outgoing;
        uint64_t m_nextReceive = 0;
        std::vector<std::optional<Payload>> m_buffered;

    public:
        enum class Receipt
        {
            OutsideWindow,
            Duplicate,
            New,
        };

        size_t WindowUsed() const noexcept
        {
            return m_outgoing.size();
        }

        std::error_code Queue(std::span<const std::byte> bytes)
        {
            if (bytes.size() > UdpSessionOptions::kMaxReliablePayload)
            {
                return std::make_error_code(std::errc::message_size);
            }
            if (m_outgoing.size() == kWindow)
            {
                return std::make_error_code(std::errc::operation_would_block);
            }

            m_outgoing.push_back(Pending
            {
                .Bytes = Payload(bytes.begin(), bytes.end()),
            });
            return {};
        }

        bool HasExpired(TimePoint now, std::chrono::milliseconds timeout) const
        {
            // First attempts are made in order. Later ACKs cannot extend the oldest deadline.
            return !m_outgoing.empty() && m_outgoing.front().FirstAttempt &&
                now - *m_outgoing.front().FirstAttempt >= timeout;
        }

        std::error_code Flush(TimePoint now, std::chrono::milliseconds interval, auto&& send)
        {
            std::error_code first;
            for (size_t i = 0; i < m_outgoing.size(); ++i)
            {
                auto& message = m_outgoing[i];
                if (message.Acknowledged || (message.FirstAttempt && now - message.LastAttempt < interval))
                {
                    continue;
                }

                if (!message.FirstAttempt)
                {
                    message.FirstAttempt = now;
                }
                message.LastAttempt = now;
                const auto error = send(m_sendBase + i, message.Bytes, message.WasSent);
                if (!error)
                {
                    message.WasSent = true;
                }
                else if (!first)
                {
                    first = error;
                }
            }
            return first;
        }

        bool Acknowledge(uint64_t sequence)
        {
            const auto offset = sequence - m_sendBase;
            if (offset >= m_outgoing.size() || !m_outgoing[offset].WasSent || m_outgoing[offset].Acknowledged)
            {
                return false;
            }

            // Retain the gap even if later messages arrived. The receiver cannot buffer beyond it.
            m_outgoing[offset].Acknowledged = true;
            if (offset == 0)
            {
                const auto next = std::ranges::find(m_outgoing, false, &Pending::Acknowledged);
                m_sendBase += static_cast<uint64_t>(next - m_outgoing.begin());
                m_outgoing.erase(m_outgoing.begin(), next);
            }
            return true;
        }

        Receipt Classify(uint64_t sequence) const
        {
            // Unsigned distances cover wraparound. Only the preceding window may need a repeat ACK.
            if (sequence - m_nextReceive >= kWindow)
            {
                return m_nextReceive - sequence <= kWindow ? Receipt::Duplicate : Receipt::OutsideWindow;
            }
            if (!m_buffered.empty() && m_buffered[sequence % kWindow])
            {
                return Receipt::Duplicate;
            }
            return Receipt::New;
        }

        void Receive(uint64_t sequence, std::span<const std::byte> bytes, auto&& deliver)
        {
            if (sequence != m_nextReceive)
            {
                if (m_buffered.empty())
                {
                    m_buffered.resize(kWindow);
                }
                m_buffered[sequence % kWindow].emplace(bytes.begin(), bytes.end());
                return;
            }

            deliver(bytes);
            ++m_nextReceive;
            while (!m_buffered.empty() && m_buffered[m_nextReceive % kWindow])
            {
                auto& slot = m_buffered[m_nextReceive % kWindow];
                deliver(*slot);
                slot.reset();
                ++m_nextReceive;
            }
        }
    };
}
