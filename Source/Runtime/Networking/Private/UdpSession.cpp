#include "UdpSession.h"
#include "UdpPacket.h"
#include "UdpReliableStream.h"
#include <deque>
#include <map>
#include <random>
#include <stdexcept>

namespace libe
{
    namespace
    {
        using namespace udp;
        constexpr size_t kReceiveBudget = 64;
        using TimePoint = std::chrono::steady_clock::time_point;
        using Reason = UdpDisconnectReason;
        using Event = UdpEventType;

        enum class Phase
        {
            Starting,
            AwaitingChallenge,
            Challenged,
            Joining,
            AwaitingDecision,
            AwaitingConfirmation,
            Connected,
        };

        void RecordSent(UdpTrafficStats& traffic, size_t bytes) noexcept
        {
            ++traffic.SentPackets;
            traffic.SentBytes += bytes;
        }

        void RecordReceived(UdpTrafficStats& traffic, size_t bytes) noexcept
        {
            ++traffic.ReceivedPackets;
            traffic.ReceivedBytes += bytes;
        }

        struct Peer
        {
            Ipv4Endpoint Address;
            uint64_t Attempt;
            UdpConnectionId Id;
            Phase Status;
            TimePoint LastReceived = {};
            TimePoint LastControl = {};
            UdpReliableStream Reliable = {};
            UdpTrafficStats Traffic = {};
            uint64_t ReliableRetransmissions = 0;
            uint64_t RetransmittedBytes = 0;

            std::optional<UdpConnectionStats> GetStats() const noexcept
            {
                if (Status != Phase::Connected)
                {
                    return std::nullopt;
                }
                return UdpConnectionStats
                {
                    .Traffic = Traffic,
                    .ReliableRetransmissions = ReliableRetransmissions,
                    .RetransmittedBytes = RetransmittedBytes,
                    .ReliableWindowUsed = Reliable.WindowUsed(),
                };
            }

            bool HasExpired(TimePoint now, std::chrono::milliseconds timeout) const
            {
                return now - LastReceived >= timeout || Reliable.HasExpired(now, timeout);
            }

            bool Matches(Ipv4Endpoint sender, const Packet& packet) const
            {
                return Address == sender && Attempt == packet.Attempt && Id == packet.Id;
            }
        };

        struct Session
        {
            UdpSocket Socket;
            UdpSessionOptions Options;
            std::random_device Random;
            std::deque<UdpEvent> Events;
            UdpTrafficStats Traffic;

            Session(Ipv4Endpoint local, UdpSessionOptions options)
                : Socket(local), Options(options)
            {
                using namespace std::chrono_literals;
                if (options.RetryInterval <= 0ms || options.KeepAliveInterval <= 0ms ||
                    options.Timeout <= options.RetryInterval || options.Timeout <= options.KeepAliveInterval)
                {
                    throw std::invalid_argument("UDP intervals must be positive and shorter than the timeout.");
                }
            }

            uint64_t NewId()
            {
                return std::uniform_int_distribution<uint64_t>(1)(Random);
            }

            void Emit(const Peer& peer, Event type, std::span<const std::byte> payload = {}, Reason reason = Reason::None)
            {
                Events.push_back(UdpEvent
                {
                    .Type = type,
                    .Id = peer.Id,
                    .Peer = peer.Address,
                    .Reason = reason,
                    .Payload = std::vector<std::byte>(payload.begin(), payload.end()),
                });
            }

            std::optional<UdpEvent> Poll()
            {
                if (Events.empty())
                {
                    return std::nullopt;
                }

                auto event = std::move(Events.front());
                Events.pop_front();
                return event;
            }

            std::error_code SendPacket(Peer& peer, Kind type, std::span<const std::byte> bytes = {},
                uint64_t sequence = 0, bool retransmission = false)
            {
                const auto maxSize = HasSequence(type)
                    ? UdpSessionOptions::kMaxReliablePayload
                    : UdpSessionOptions::kMaxPayload;
                if (bytes.size() > maxSize)
                {
                    return std::make_error_code(std::errc::message_size);
                }

                Buffer buffer;
                const Packet packet
                {
                    .Type = type,
                    .Version = Options.ProtocolVersion,
                    .Attempt = peer.Attempt,
                    .Id = peer.Id,
                    .Payload = bytes,
                    .Sequence = sequence,
                };
                const auto datagram = Encode(buffer, packet);
                const auto error = Socket.SendTo(peer.Address, datagram);
                if (error)
                {
                    return error;
                }

                RecordSent(Traffic, datagram.size());
                if (peer.Status == Phase::Connected)
                {
                    RecordSent(peer.Traffic, datagram.size());
                    if (retransmission)
                    {
                        ++peer.ReliableRetransmissions;
                        peer.RetransmittedBytes += datagram.size();
                    }
                }
                return {};
            }

            std::error_code FlushReliable(Peer& peer, TimePoint now)
            {
                return peer.Reliable.Flush(now, Options.RetryInterval, [&](uint64_t sequence, const auto& bytes, bool retry)
                {
                    return SendPacket(peer, Kind::ReliableData, bytes, sequence, retry);
                });
            }

            void Receive(std::error_code& error, auto&& handle)
            {
                // Charge invalid and oversized packets to the same per-tick budget.
                Buffer buffer;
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
                        Record(error, result.Error);
                        break;
                    }

                    RecordReceived(Traffic, result.Size);
                    if (const auto packet = Decode(std::span(buffer).first(result.Size)))
                    {
                        Record(error, handle(result.Sender, *packet));
                    }
                }
            }

            // A socket error on one peer must not stop timers or other peers.
            static void Record(std::error_code& first, std::error_code error)
            {
                if (!first)
                {
                    first = error;
                }
            }

            void Confirm(Peer& peer, TimePoint now)
            {
                peer.LastReceived = now;
                if (peer.Status != Phase::Connected)
                {
                    peer.Status = Phase::Connected;
                    peer.LastControl = now;
                    Emit(peer, Event::Connected);
                }
            }

            std::error_code OnTraffic(Peer& peer, const Packet& packet, TimePoint now)
            {
                if (packet.Type == Kind::Ack)
                {
                    if (peer.Status != Phase::Connected)
                    {
                        return {};
                    }
                    RecordReceived(peer.Traffic, packet.ReceivedBytes);
                    if (peer.Reliable.Acknowledge(packet.Sequence))
                    {
                        peer.LastReceived = now;
                    }
                    return {};
                }
                if (packet.Type == Kind::ReliableData)
                {
                    using Receipt = UdpReliableStream::Receipt;
                    const auto receipt = peer.Reliable.Classify(packet.Sequence);
                    if (receipt == Receipt::OutsideWindow || (receipt == Receipt::Duplicate && peer.Status != Phase::Connected))
                    {
                        return {};
                    }
                    RecordReceived(peer.Traffic, packet.ReceivedBytes);
                    if (receipt == Receipt::New)
                    {
                        Confirm(peer, now);
                        peer.Reliable.Receive(packet.Sequence, packet.Payload, [&](std::span<const std::byte> bytes)
                        {
                            Emit(peer, Event::ReliableData, bytes);
                        });
                    }
                    // A lost ACK must not cause a second delivery or refresh the inactivity timer.
                    return SendPacket(peer, Kind::Ack, {}, packet.Sequence);
                }
                if (packet.Type == Kind::Heartbeat || packet.Type == Kind::Data)
                {
                    RecordReceived(peer.Traffic, packet.ReceivedBytes);
                    Confirm(peer, now);
                    if (packet.Type == Kind::Data)
                    {
                        Emit(peer, Event::Data, packet.Payload);
                    }
                }
                return {};
            }
        };
    }

    struct UdpServer::State : Session
    {
        TimePoint LastTick = {};
        size_t MaxConnections;
        std::deque<Peer> Challenges;
        std::map<UdpConnectionId, Peer> Peers;

        State(Ipv4Endpoint local, size_t maxConnections, UdpSessionOptions options)
            : Session(local, options), MaxConnections(maxConnections)
        {
            if (maxConnections == 0)
            {
                throw std::invalid_argument("A UDP server requires at least one connection slot.");
            }
        }

        std::error_code OnHello(Ipv4Endpoint sender, const Packet& packet, TimePoint now)
        {
            Peer peer
            {
                .Address = sender,
                .Attempt = packet.Attempt,
                .Id = 0,
                .Status = Phase::Challenged,
                .LastReceived = now,
            };
            if (packet.Version != Options.ProtocolVersion)
            {
                return SendPacket(peer, Kind::Incompatible);
            }

            for (const auto& [id, current] : Peers)
            {
                if (current.Address == sender && current.Attempt == packet.Attempt)
                {
                    return {};
                }
            }
            if (Peers.size() == MaxConnections)
            {
                return SendPacket(peer, Kind::Full);
            }
            for (auto& challenge : Challenges)
            {
                if (challenge.Address == sender && challenge.Attempt == packet.Attempt)
                {
                    return SendPacket(challenge, Kind::Challenge);
                }
            }

            // Unconfirmed source addresses do not consume admission slots.
            if (Challenges.size() == std::max(MaxConnections, kReceiveBudget))
            {
                Challenges.pop_front();
            }
            do
            {
                peer.Id = NewId();
            } while (Peers.contains(peer.Id) || std::ranges::find(Challenges, peer.Id, &Peer::Id) != Challenges.end());

            Challenges.push_back(peer);
            return SendPacket(peer, Kind::Challenge);
        }

        std::error_code OnJoin(Ipv4Endpoint sender, const Packet& packet)
        {
            const auto it = std::ranges::find(Challenges, packet.Id, &Peer::Id);
            if (it == Challenges.end() || !it->Matches(sender, packet))
            {
                return {};
            }

            auto peer = *it;
            Challenges.erase(it);
            if (Peers.size() == MaxConnections)
            {
                peer.Id = 0;
                return SendPacket(peer, Kind::Full);
            }

            peer.Status = Phase::AwaitingDecision;
            Peers.emplace(peer.Id, peer);
            Emit(peer, Event::ConnectionRequested, packet.Payload);
            return {};
        }

        std::error_code Handle(Ipv4Endpoint sender, const Packet& packet, TimePoint now)
        {
            if (packet.Type == Kind::Hello)
            {
                return OnHello(sender, packet, now);
            }

            if (packet.Version != Options.ProtocolVersion)
            {
                return {};
            }
            if (packet.Type == Kind::Join)
            {
                return OnJoin(sender, packet);
            }

            const auto it = Peers.find(packet.Id);
            if (it == Peers.end() || !it->second.Matches(sender, packet))
            {
                return {};
            }

            auto& peer = it->second;
            if (packet.Type == Kind::Close)
            {
                Emit(peer, Event::Disconnected, {}, Reason::Remote);
                Peers.erase(it);
            }
            else if (peer.Status == Phase::AwaitingConfirmation || peer.Status == Phase::Connected)
            {
                return OnTraffic(peer, packet, now);
            }
            return {};
        }

        std::error_code Close(UdpConnectionId id, bool reject)
        {
            const auto it = Peers.find(id);
            if (it == Peers.end() || (reject && it->second.Status != Phase::AwaitingDecision))
            {
                return std::make_error_code(std::errc::not_connected);
            }

            const auto error = SendPacket(it->second, reject ? Kind::Rejected : Kind::Close);
            Emit(it->second, Event::Disconnected, {}, reject ? Reason::Rejected : Reason::Local);
            Peers.erase(it);
            return error;
        }
    };

    UdpServer::UdpServer(Ipv4Endpoint local, size_t maxConnections, UdpSessionOptions options)
        : m_state(std::make_unique<State>(local, maxConnections, options))
    {
    }

    UdpServer::~UdpServer() noexcept = default;

    Ipv4Endpoint UdpServer::GetLocalEndpoint() const noexcept
    {
        return m_state->Socket.GetLocalEndpoint();
    }

    UdpTrafficStats UdpServer::GetTraffic() const noexcept
    {
        return m_state->Traffic;
    }

    std::optional<UdpConnectionStats> UdpServer::GetStats(UdpConnectionId id) const noexcept
    {
        const auto it = m_state->Peers.find(id);
        return it == m_state->Peers.end() ? std::nullopt : it->second.GetStats();
    }

    std::optional<UdpEvent> UdpServer::PollEvent()
    {
        return m_state->Poll();
    }

    std::error_code UdpServer::Tick(TimePoint now)
    {
        auto& state = *m_state;
        if (!state.Events.empty())
        {
            return std::make_error_code(std::errc::operation_in_progress);
        }

        state.LastTick = now;
        while (!state.Challenges.empty() && now - state.Challenges.front().LastReceived >= state.Options.Timeout)
        {
            state.Challenges.pop_front();
        }

        std::error_code error;
        for (auto it = state.Peers.begin(); it != state.Peers.end();)
        {
            auto& peer = it->second;
            if (peer.HasExpired(now, state.Options.Timeout))
            {
                state.Emit(peer, Event::Disconnected, {}, Reason::Timeout);
                it = state.Peers.erase(it);
                continue;
            }

            const bool connected = peer.Status == Phase::Connected;
            if ((connected || peer.Status == Phase::AwaitingConfirmation) &&
                now - peer.LastControl >= (connected ? state.Options.KeepAliveInterval : state.Options.RetryInterval))
            {
                peer.LastControl = now;
                Session::Record(error, state.SendPacket(peer, connected ? Kind::Heartbeat : Kind::Welcome));
            }
            ++it;
        }

        state.Receive(error, [&](Ipv4Endpoint sender, const Packet& packet)
        {
            return state.Handle(sender, packet, now);
        });
        for (auto& [id, peer] : state.Peers)
        {
            Session::Record(error, state.FlushReliable(peer, now));
        }
        return error;
    }

    std::error_code UdpServer::Accept(UdpConnectionId id)
    {
        const auto it = m_state->Peers.find(id);
        if (it == m_state->Peers.end() || it->second.Status != Phase::AwaitingDecision)
        {
            return std::make_error_code(std::errc::not_connected);
        }

        auto& peer = it->second;
        peer.Status = Phase::AwaitingConfirmation;
        peer.LastControl = m_state->LastTick;
        return m_state->SendPacket(peer, Kind::Welcome);
    }

    std::error_code UdpServer::Reject(UdpConnectionId id)
    {
        return m_state->Close(id, true);
    }

    std::error_code UdpServer::Send(UdpConnectionId id, std::span<const std::byte> bytes)
    {
        const auto it = m_state->Peers.find(id);
        if (it == m_state->Peers.end() || it->second.Status != Phase::Connected)
        {
            return std::make_error_code(std::errc::not_connected);
        }
        return m_state->SendPacket(it->second, Kind::Data, bytes);
    }

    std::error_code UdpServer::SendReliable(UdpConnectionId id, std::span<const std::byte> bytes)
    {
        const auto it = m_state->Peers.find(id);
        if (it == m_state->Peers.end() || it->second.Status != Phase::Connected)
        {
            return std::make_error_code(std::errc::not_connected);
        }
        return it->second.Reliable.Queue(bytes);
    }

    std::error_code UdpServer::Disconnect(UdpConnectionId id)
    {
        return m_state->Close(id, false);
    }

    struct UdpClient::State : Session
    {
        using Session::Session;
        std::optional<Peer> Server;
        std::vector<std::byte> Request;

        void End(Reason reason)
        {
            Emit(*Server, Event::Disconnected, {}, reason);
            Server.reset();
            Request.clear();
        }

        std::error_code Handle(Ipv4Endpoint sender, const Packet& packet, TimePoint now)
        {
            if (!Server || Server->Address != sender || Server->Attempt != packet.Attempt)
            {
                return {};
            }

            auto& peer = *Server;
            if (peer.Status == Phase::AwaitingChallenge && packet.Type == Kind::Incompatible)
            {
                End(Reason::IncompatibleProtocol);
                return {};
            }
            if (packet.Version != Options.ProtocolVersion)
            {
                return {};
            }

            if (peer.Status != Phase::Connected && packet.Type == Kind::Full)
            {
                End(Reason::ServerFull);
                return {};
            }
            if (peer.Status == Phase::AwaitingChallenge)
            {
                if (packet.Type == Kind::Challenge)
                {
                    peer.Id = packet.Id;
                    peer.Status = Phase::Joining;
                    peer.LastControl = now;
                    return SendPacket(peer, Kind::Join, Request);
                }
                return {};
            }
            if (packet.Id != peer.Id)
            {
                return {};
            }

            if (packet.Type == Kind::Close)
            {
                End(Reason::Remote);
            }
            else if (packet.Type == Kind::Rejected && peer.Status == Phase::Joining)
            {
                End(Reason::Rejected);
            }
            else if (packet.Type == Kind::Welcome)
            {
                if (peer.Status == Phase::Joining)
                {
                    Request.clear();
                    Confirm(peer, now);
                }
                // Repeat confirmation if our first heartbeat was lost.
                return SendPacket(peer, Kind::Heartbeat);
            }
            else if (peer.Status == Phase::Connected)
            {
                return OnTraffic(peer, packet, now);
            }
            return {};
        }

        std::error_code Advance(TimePoint now)
        {
            if (!Server)
            {
                return {};
            }

            auto& peer = *Server;
            if (peer.Status == Phase::Starting)
            {
                peer.Status = Phase::AwaitingChallenge;
                peer.LastReceived = now;
            }
            else if (peer.HasExpired(now, Options.Timeout))
            {
                End(Reason::Timeout);
                return {};
            }
            else if (now - peer.LastControl < (peer.Status == Phase::Connected ? Options.KeepAliveInterval : Options.RetryInterval))
            {
                return {};
            }

            peer.LastControl = now;
            if (peer.Status == Phase::Joining)
            {
                return SendPacket(peer, Kind::Join, Request);
            }
            return SendPacket(peer, peer.Status == Phase::Connected ? Kind::Heartbeat : Kind::Hello);
        }
    };

    UdpClient::UdpClient(Ipv4Endpoint local, UdpSessionOptions options)
        : m_state(std::make_unique<State>(local, options))
    {
    }

    UdpClient::~UdpClient() noexcept = default;

    Ipv4Endpoint UdpClient::GetLocalEndpoint() const noexcept
    {
        return m_state->Socket.GetLocalEndpoint();
    }

    UdpTrafficStats UdpClient::GetTraffic() const noexcept
    {
        return m_state->Traffic;
    }

    std::optional<UdpConnectionStats> UdpClient::GetStats() const noexcept
    {
        return m_state->Server ? m_state->Server->GetStats() : std::nullopt;
    }

    std::optional<UdpEvent> UdpClient::PollEvent()
    {
        return m_state->Poll();
    }

    std::error_code UdpClient::Tick(TimePoint now)
    {
        auto& state = *m_state;
        if (!state.Events.empty())
        {
            return std::make_error_code(std::errc::operation_in_progress);
        }

        auto error = state.Advance(now);
        state.Receive(error, [&](Ipv4Endpoint sender, const Packet& packet)
        {
            return state.Handle(sender, packet, now);
        });
        if (state.Server)
        {
            Session::Record(error, state.FlushReliable(*state.Server, now));
        }
        return error;
    }

    std::error_code UdpClient::Connect(Ipv4Endpoint server, std::span<const std::byte> request)
    {
        auto& state = *m_state;
        if (state.Server || !state.Events.empty())
        {
            return std::make_error_code(std::errc::operation_in_progress);
        }
        if (server.Port == 0 || server == Ipv4Endpoint::Any(server.Port))
        {
            return std::make_error_code(std::errc::invalid_argument);
        }
        if (request.size() > UdpSessionOptions::kMaxPayload)
        {
            return std::make_error_code(std::errc::message_size);
        }

        state.Request.assign(request.begin(), request.end());
        state.Server = Peer
        {
            .Address = server,
            .Attempt = state.NewId(),
            .Id = 0,
            .Status = Phase::Starting,
        };
        return {};
    }

    std::error_code UdpClient::Send(std::span<const std::byte> bytes)
    {
        if (!m_state->Server || m_state->Server->Status != Phase::Connected)
        {
            return std::make_error_code(std::errc::not_connected);
        }
        return m_state->SendPacket(*m_state->Server, Kind::Data, bytes);
    }

    std::error_code UdpClient::SendReliable(std::span<const std::byte> bytes)
    {
        if (!m_state->Server || m_state->Server->Status != Phase::Connected)
        {
            return std::make_error_code(std::errc::not_connected);
        }
        return m_state->Server->Reliable.Queue(bytes);
    }

    std::error_code UdpClient::Disconnect()
    {
        if (!m_state->Server)
        {
            return std::make_error_code(std::errc::not_connected);
        }

        std::error_code error;
        if (m_state->Server->Id != 0)
        {
            error = m_state->SendPacket(*m_state->Server, Kind::Close);
        }
        m_state->End(Reason::Local);
        return error;
    }
}
