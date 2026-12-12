#include "UdpSimulator.h"
#include "UdpPacket.h"
#include <map>
#include <random>
#include <stdexcept>

namespace libe
{
    namespace
    {
        using namespace std::chrono_literals;
        using TimePoint = std::chrono::steady_clock::time_point;
        constexpr size_t kReceiveBudget = 64;
        constexpr size_t kQueueLimit = 512;

        bool IsValid(const UdpLinkOptions& options)
        {
            const auto validTime = [](std::chrono::milliseconds time)
            {
                return time >= 0ms && time <= 1h;
            };
            const auto validRate = [](float rate)
            {
                return rate >= 0 && rate <= 1;
            };
            return validTime(options.Delay) && validTime(options.Jitter) && validTime(options.ReorderDelay) &&
                validRate(options.LossRate) && validRate(options.DuplicateRate) && validRate(options.ReorderRate);
        }

        struct Link
        {
            Ipv4Endpoint Destination;
            UdpLinkOptions Options;
            std::mt19937 Random;
            UdpLinkStats Stats = {};
            // Equivalent keys retain insertion order, including packets received in one tick.
            std::multimap<TimePoint, std::vector<std::byte>> Queue;

            Link(Ipv4Endpoint destination, UdpLinkOptions options, uint32_t seed)
                : Destination(destination), Options(options), Random(seed)
            {
            }

            UdpLinkStats GetStats() const noexcept
            {
                auto snapshot = Stats;
                snapshot.Pending = Queue.size();
                return snapshot;
            }

            // Map the specified mt19937 sequence directly so the decisions also match across standard libraries.
            bool Chance(float rate)
            {
                return Random() < static_cast<double>(rate) * (std::mt19937::max() + 1.0);
            }

            void Receive(TimePoint now, std::span<const std::byte> bytes)
            {
                ++Stats.Received;
                if (Chance(Options.LossRate))
                {
                    ++Stats.Lost;
                    return;
                }

                const auto range = static_cast<uint64_t>(2 * Options.Jitter.count() + 1);
                const auto jitter = std::chrono::milliseconds((Random() * range) >> 32) - Options.Jitter;
                auto delay = std::max(0ms, Options.Delay + jitter);
                if (Chance(Options.ReorderRate))
                {
                    delay += Options.ReorderDelay;
                    ++Stats.ExtraDelayed;
                }
                const auto due = now > TimePoint::max() - delay ? TimePoint::max() : now + delay;
                const bool duplicate = Chance(Options.DuplicateRate);
                Stats.Duplicated += duplicate;
                const size_t copies = duplicate ? 2 : 1;
                for (size_t i = 0; i < copies; ++i)
                {
                    if (Queue.size() == kQueueLimit)
                    {
                        ++Stats.QueueDrops;
                        continue;
                    }
                    Queue.emplace(due, std::vector<std::byte>(bytes.begin(), bytes.end()));
                }
            }

            std::error_code Forward(UdpSocket& socket, TimePoint now, size_t& budget)
            {
                while (budget > 0 && !Queue.empty() && Queue.begin()->first <= now)
                {
                    auto packet = Queue.begin();
                    if (const auto error = socket.SendTo(Destination, packet->second))
                    {
                        return error;
                    }
                    Queue.erase(packet);
                    --budget;
                    ++Stats.Forwarded;
                }
                return {};
            }
        };
    }

    struct UdpSimulator::State
    {
        UdpSocket Socket{Ipv4Endpoint::Loopback(0)};
        Link ToServer;
        Link ToClient;
        TimePoint LastTick = TimePoint::min();

        State(Ipv4Endpoint client, Ipv4Endpoint server, const UdpSimulationOptions& options)
            : ToServer(server, options.ClientToServer, options.Seed),
              ToClient(client, options.ServerToClient, options.Seed ^ 0x9e3779b9u)
        {
        }

        std::error_code Receive(TimePoint now)
        {
            udp::Buffer buffer;
            for (size_t i = 0; i < kReceiveBudget; ++i)
            {
                const auto result = Socket.ReceiveFrom(buffer);
                if (result.Error == std::errc::operation_would_block)
                {
                    break;
                }
                if (result.Error == std::errc::message_size)
                {
                    continue;
                }
                if (result.Error)
                {
                    return result.Error;
                }

                const auto bytes = std::span(buffer).first(result.Size);
                if (result.Sender == ToClient.Destination)
                {
                    ToServer.Receive(now, bytes);
                }
                else if (result.Sender == ToServer.Destination)
                {
                    ToClient.Receive(now, bytes);
                }
            }
            return {};
        }
    };

    UdpSimulator::UdpSimulator(Ipv4Endpoint client, Ipv4Endpoint server, UdpSimulationOptions options)
    {
        const auto loopback = Ipv4Endpoint::Loopback(0).Address;
        if (client.Address != loopback || server.Address != loopback || client.Port == 0 ||
            server.Port == 0 || client == server)
        {
            throw std::invalid_argument("UDP simulation requires two distinct bound loopback endpoints.");
        }
        if (!IsValid(options.ClientToServer) || !IsValid(options.ServerToClient))
        {
            throw std::invalid_argument("UDP simulation requires rates in [0, 1] and delays in [0ms, 1h].");
        }
        m_state = std::make_unique<State>(client, server, options);
    }

    UdpSimulator::~UdpSimulator() noexcept = default;

    Ipv4Endpoint UdpSimulator::GetLocalEndpoint() const noexcept
    {
        return m_state->Socket.GetLocalEndpoint();
    }

    UdpSimulationStats UdpSimulator::GetStats() const noexcept
    {
        return UdpSimulationStats
        {
            .ClientToServer = m_state->ToServer.GetStats(),
            .ServerToClient = m_state->ToClient.GetStats(),
        };
    }

    std::error_code UdpSimulator::Tick(TimePoint now)
    {
        auto& state = *m_state;
        if (now < state.LastTick)
        {
            return std::make_error_code(std::errc::invalid_argument);
        }
        state.LastTick = now;

        // Release due packets before admitting new ones. Forward zero-delay arrivals in this same tick.
        size_t toServerBudget = 2 * kReceiveBudget;
        size_t toClientBudget = 2 * kReceiveBudget;
        auto toServer = state.ToServer.Forward(state.Socket, now, toServerBudget);
        auto toClient = state.ToClient.Forward(state.Socket, now, toClientBudget);
        const auto received = state.Receive(now);
        if (!toServer)
        {
            toServer = state.ToServer.Forward(state.Socket, now, toServerBudget);
        }
        if (!toClient)
        {
            toClient = state.ToClient.Forward(state.Socket, now, toClientBudget);
        }
        if (received)
        {
            return received;
        }
        return toServer ? toServer : toClient;
    }
}
