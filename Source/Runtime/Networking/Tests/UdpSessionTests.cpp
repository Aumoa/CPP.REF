#include "UdpMessages.h"
#include "UdpSimulator.h"
#include "String_.h"
#include <chrono>
#include <stdexcept>
#include <thread>

namespace
{
    using namespace libe;
    using namespace std::chrono_literals;
    using Clock = std::chrono::steady_clock;
    using Event = UdpEventType;
    using Reason = UdpDisconnectReason;

    constexpr auto kLocal = Ipv4Endpoint::Loopback(0);
    constexpr UdpSessionOptions kOptions
    {
        .ProtocolVersion = 0x1234,
        .RetryInterval = 50ms,
        .KeepAliveInterval = 200ms,
        .Timeout = 1s,
    };

    void Require(bool condition, const char* reason)
    {
        if (!condition)
        {
            throw std::runtime_error(reason);
        }
    }

    void Check(std::error_code error)
    {
        if (error)
        {
            throw std::system_error(error);
        }
    }

    void WaitUntil(auto&& ready)
    {
        const auto deadline = Clock::now() + 2s;
        while (!ready())
        {
            Require(Clock::now() < deadline, "Timed out waiting for loopback traffic.");
            std::this_thread::sleep_for(1ms);
        }
    }

    UdpEvent Next(auto& owner, Clock::time_point now, Event type, Reason reason = Reason::None)
    {
        auto event = owner.PollEvent();
        WaitUntil([&]()
        {
            if (!event)
            {
                Check(owner.Tick(now));
                event = owner.PollEvent();
            }
            return event.has_value();
        });

        Require(event->Type == type && event->Reason == reason, "Unexpected UDP session event.");
        return std::move(*event);
    }

    struct Sample
    {
        static constexpr uint16_t kMessageId = 0x1234;
        static constexpr bool kReliable = false;
        uint16_t Value = 0;
        bool Enabled = false;

        void Serialize(Archive& archive)
        {
            archive << Value << Enabled;
        }
    };

    struct Notice
    {
        static constexpr uint16_t kMessageId = 7;
        static constexpr bool kReliable = true;
        String Text;

        void Serialize(Archive& archive)
        {
            archive << Text;
        }
    };

    void TestMessages(UdpServer& server, UdpClient& client, UdpConnectionId id, Clock::time_point now)
    {
        using Messages = UdpMessages<Notice, Sample>;
        const Sample sample
        {
            .Value = 0x5678,
            .Enabled = true,
        };
        Check(Messages::Send(client, sample));
        auto update = Next(server, now, Event::Data);
        const std::vector expected =
        {
            std::byte{0x12}, std::byte{0x34}, std::byte{0x78}, std::byte{0x56}, std::byte{1},
        };
        Require(update.Payload == expected, "Changed message ID or archive byte order.");

        constexpr size_t maxUnits = (UdpSessionOptions::kMaxReliablePayload - sizeof(uint16_t) - sizeof(uint64_t)) /
            sizeof(char16_t);
        Notice notice
        {
            .Text = String(u'x', maxUnits + 1),
        };
        Require(Messages::Send(server, id, notice) == std::errc::message_size, "Queued oversized typed data.");
        notice.Text = String(u'x', maxUnits);
        Check(Messages::Send(server, id, notice));
        Check(server.Tick(now));
        auto reply = Next(client, now, Event::ReliableData);
        Require(reply.Payload.size() == UdpSessionOptions::kMaxReliablePayload, "Wrong reliable message budget.");

        int calls = 0;
        auto handle = [&](UdpConnectionId sender, const auto& value)
        {
            ++calls;
            Require(sender == id, "Wrong message sender.");
            if constexpr (std::same_as<std::remove_cvref_t<decltype(value)>, Sample>)
            {
                Require(value.Value == sample.Value && value.Enabled, "Wrong sample.");
            }
            else
            {
                Require(value.Text == notice.Text, "Wrong notice.");
            }
        };
        Require(Messages::Dispatch(update, handle) && Messages::Dispatch(reply, handle) && calls == 2,
            "Failed to dispatch typed messages.");

        Require(!UdpMessages<Notice>::Dispatch(update, handle), "Accepted an unlisted type.");
        update.Type = Event::ConnectionRequested;
        Require(!Messages::Dispatch(update, handle), "Parsed a join request as a message.");
        update.Type = Event::ReliableData;
        Require(!Messages::Dispatch(update, handle), "Accepted wrong delivery mode.");
        update.Type = Event::Data;
        update.Payload.push_back(std::byte{});
        Require(!Messages::Dispatch(update, handle), "Ignored trailing data.");
        update.Payload.pop_back();
        update.Payload.back() = std::byte{2};
        Require(!Messages::Dispatch(update, handle), "Accepted an invalid bool.");
        update.Payload.resize(1);
        Require(!Messages::Dispatch(update, handle), "Accepted a truncated ID.");
        reply.Payload.pop_back();
        Require(!Messages::Dispatch(reply, handle), "Accepted a truncated string.");
        reply.Payload[9] = std::byte{255};
        Require(!Messages::Dispatch(reply, handle) && calls == 2, "Delivered malformed message data.");
    }

    void TestAdmission()
    {
        UdpServer server(kLocal, 1, kOptions);
        UdpClient client(kLocal, kOptions);
        UdpClient other(kLocal, kOptions);
        const auto address = server.GetLocalEndpoint();
        Clock::time_point now{};
        const std::vector request = {std::byte{1}, std::byte{0}, std::byte{255}};

        auto join = [&]()
        {
            Check(client.Connect(address, request));
            Require(client.Send({}) == std::errc::not_connected, "Sent before approval.");
            Require(client.SendReliable({}) == std::errc::not_connected, "Queued before approval.");
            std::optional<UdpEvent> event;
            WaitUntil([&]()
            {
                Check(client.Tick(now));
                Check(server.Tick(now));
                event = server.PollEvent();
                return event.has_value();
            });
            Require(event->Type == Event::ConnectionRequested && event->Payload == request &&
                event->Peer == client.GetLocalEndpoint() && event->Id != 0, "Invalid admission request.");
            return event->Id;
        };

        const auto rejected = join();
        Check(server.Reject(rejected));
        Next(server, now, Event::Disconnected, Reason::Rejected);
        Next(client, now, Event::Disconnected, Reason::Rejected);

        const auto id = join();
        Require(id != rejected && server.Accept(rejected) == std::errc::not_connected, "Reused rejected request.");
        Check(server.Accept(id));
        Require(!server.GetStats(id) && !client.GetStats() && server.GetTraffic().SentPackets == 4 &&
            client.GetTraffic().SentPackets == 4, "Handshake leaked into connected stats or escaped socket totals.");
        Require(server.Send(id, {}) == std::errc::not_connected, "Sent before confirmation.");
        Require(server.SendReliable(id, {}) == std::errc::not_connected, "Queued before confirmation.");
        Require(Next(client, now, Event::Connected).Id == id && Next(server, now, Event::Connected).Id == id,
            "Mismatched connection IDs.");
        TestMessages(server, client, id, now);

        auto expectRefusal = [&](UdpClient& applicant, Reason reason)
        {
            Check(applicant.Connect(address));
            Check(applicant.Tick(now));
            WaitUntil([&]()
            {
                Check(server.Tick(now));
                Check(applicant.Tick(now));
                const auto event = applicant.PollEvent();
                if (!event)
                {
                    return false;
                }
                Require(event->Type == Event::Disconnected && event->Reason == reason, "Unexpected refusal.");
                return true;
            });
        };
        expectRefusal(other, Reason::ServerFull);
        UdpClient incompatible(kLocal);
        expectRefusal(incompatible, Reason::IncompatibleProtocol);

        std::vector<std::byte> large(UdpSessionOptions::kMaxPayload, std::byte{42});
        Check(server.Send(id, large));
        Require(Next(client, now, Event::Data).Payload == large, "Lost maximum payload.");
        large.push_back(std::byte{});
        Require(client.Send(large) == std::errc::message_size, "Sent oversized packet.");
        Check(client.Send({}));
        Require(Next(server, now, Event::Data).Payload.empty(), "Lost empty datagram.");

        const auto beforeQueue = server.GetTraffic();
        large.resize(UdpSessionOptions::kMaxReliablePayload + 1);
        Require(server.SendReliable(id, large) == std::errc::message_size, "Queued oversized reliable message.");
        large.pop_back();
        Check(server.SendReliable(id, large));
        for (size_t i = 1; i < UdpSessionOptions::kReliableWindow; ++i)
        {
            Check(server.SendReliable(id, {}));
        }
        Require(server.SendReliable(id, {}) == std::errc::operation_would_block, "Exceeded send window.");
        Require(server.GetStats(id).value().ReliableWindowUsed == UdpSessionOptions::kReliableWindow &&
            server.GetTraffic().SentBytes == beforeQueue.SentBytes, "Queued messages counted as transmissions.");
        Check(server.Tick(now));
        Require(Next(client, now, Event::ReliableData).Payload == large, "Lost maximum reliable payload.");
        for (size_t i = 1; i < UdpSessionOptions::kReliableWindow; ++i)
        {
            Require(Next(client, now, Event::ReliableData).Payload.empty(), "Lost empty reliable message.");
        }
        WaitUntil([&]()
        {
            Check(server.Tick(now));
            const auto result = server.SendReliable(id, {});
            if (result == std::errc::operation_would_block)
            {
                return false;
            }
            Check(result);
            return true;
        });
        Check(server.Tick(now));
        Next(client, now, Event::ReliableData);

        for (int i = 0; i < 8; ++i)
        {
            now += kOptions.KeepAliveInterval;
            Check(client.Tick(now));
            Check(server.Tick(now));
            Require(!server.PollEvent() && !client.PollEvent(), "Keepalive leaked events or connection expired.");
        }
        Check(server.Disconnect(id));
        Next(server, now, Event::Disconnected, Reason::Local);
        Next(client, now, Event::Disconnected, Reason::Remote);

        const auto pending = join();
        now += kOptions.Timeout;
        Require(Next(server, now, Event::Disconnected, Reason::Timeout).Id == pending, "Pending request leaked.");
        Next(client, now, Event::Disconnected, Reason::Timeout);
        Require(server.Accept(pending) == std::errc::not_connected, "Accepted expired connection.");
    }

    void TestSimulator()
    {
        UdpSocket client(kLocal);
        UdpSocket server(kLocal);
        UdpSocket other(kLocal);
        const UdpSimulationOptions options
        {
            .ClientToServer =
            {
                .Delay = 10ms,
                .Jitter = 2ms,
                .DuplicateRate = 1,
                .ReorderRate = 0.15f,
            },
            .ServerToClient =
            {
                .LossRate = 1,
            },
            .Seed = 1,
        };
        UdpSimulator relay(client.GetLocalEndpoint(), server.GetLocalEndpoint(), options);
        const auto address = relay.GetLocalEndpoint();
        const Clock::time_point start{};
        Check(other.SendTo(address, {}));
        Check(server.SendTo(address, {}));
        for (uint8_t i = 1; i <= 4; ++i)
        {
            const std::array payload = {std::byte{i}};
            Check(client.SendTo(address, payload));
            WaitUntil([&]()
            {
                Check(relay.Tick(start));
                const auto stats = relay.GetStats();
                return stats.ClientToServer.Received == i && stats.ServerToClient.Received == 1;
            });
        }

        const auto stats = relay.GetStats();
        Require(stats.ServerToClient.Lost == 1 && stats.ServerToClient.Forwarded == 0 &&
            stats.ClientToServer.Pending == 8 && stats.ClientToServer.Duplicated == 4 &&
            stats.ClientToServer.ExtraDelayed == 1, "Unexpected simulation decisions.");

        // Pin the per-direction seed sequence and use wall time only for loopback delivery.
        auto expectPair = [&](std::chrono::milliseconds delay, uint8_t value)
        {
            const auto before = relay.GetStats().ClientToServer.Forwarded;
            Check(relay.Tick(start + delay - 1ms));
            Require(relay.GetStats().ClientToServer.Forwarded == before, "Forwarded a packet early.");
            Check(relay.Tick(start + delay));
            Require(relay.GetStats().ClientToServer.Forwarded == before + 2, "Missed a simulated deadline.");
            for (int i = 0; i < 2; ++i)
            {
                std::array<std::byte, 1> buffer;
                UdpReceiveResult result;
                WaitUntil([&]()
                {
                    result = server.ReceiveFrom(buffer);
                    return result.Error != std::errc::operation_would_block;
                });
                Check(result.Error);
                Require(result.Sender == address && result.Size == 1 && buffer[0] == std::byte{value},
                    "Changed simulated delivery order or payload.");
            }
        };
        expectPair(8ms, 2);
        expectPair(9ms, 4);
        expectPair(12ms, 1);
        expectPair(59ms, 3);
        Require(relay.GetStats().ClientToServer.Pending == 0 && relay.Tick(start) == std::errc::invalid_argument,
            "Failed to drain simulated traffic or accepted a clock reversal.");
    }

    // Forward packets manually to control loss, duplication and stale traffic without depending on header offsets.
    void TestRetries()
    {
        UdpServer server(kLocal, 1, kOptions);
        UdpSocket relay(kLocal);
        UdpClient client(kLocal, kOptions);
        Clock::time_point now{};
        const auto toServer = server.GetLocalEndpoint();
        const auto toClient = client.GetLocalEndpoint();

        auto capture = [&](auto& owner)
        {
            std::array<std::byte, 1200> bytes;
            UdpReceiveResult result;
            WaitUntil([&]()
            {
                Check(owner.Tick(now));
                result = relay.ReceiveFrom(bytes);
                return result.Error != std::errc::operation_would_block;
            });
            Check(result.Error);
            Require(result.Sender == owner.GetLocalEndpoint(), "Unexpected sender.");
            return std::vector<std::byte>(bytes.begin(), bytes.begin() + result.Size);
        };

        Check(client.Connect(relay.GetLocalEndpoint()));
        const auto hello = capture(client);
        now += kOptions.RetryInterval;
        Require(capture(client) == hello, "Retry changed attempt.");
        Check(relay.SendTo(toServer, hello));
        Check(relay.SendTo(toClient, capture(server)));
        const auto join = capture(client);
        Check(relay.SendTo(toServer, join));
        const auto id = Next(server, now, Event::ConnectionRequested).Id;
        Check(relay.SendTo(toServer, join));
        Check(server.Accept(id));
        const auto welcome = capture(server);
        now += kOptions.RetryInterval;
        Require(capture(server) == welcome, "Lost welcome was not retried.");
        Require(capture(client) == join, "Lost join was not retried.");
        Check(relay.SendTo(toClient, welcome));
        Next(client, now, Event::Connected);
        const auto confirmation = capture(client);
        Check(relay.SendTo(toClient, welcome));
        Require(capture(client) == confirmation, "Lost confirmation was not retried.");
        Check(relay.SendTo(toServer, confirmation));
        Require(Next(server, now, Event::Connected).Id == id, "Duplicate admission.");
        const auto initial = client.GetStats().value();
        Require(initial.Traffic.SentBytes == confirmation.size() * 2 && initial.Traffic.ReceivedPackets == 0 &&
            server.GetStats(id).value().Traffic.ReceivedBytes == confirmation.size(), "Wrong confirmation stats.");

        // Drop the first message. Its successor must wait, but ordinary data must pass.
        std::vector payload = {std::byte{42}};
        Check(client.SendReliable(payload));
        payload.clear();
        Check(client.SendReliable({}));
        const auto first = capture(client);
        const auto later = capture(client);
        Check(relay.SendTo(toServer, later));
        const auto laterAck = capture(server);
        Check(relay.SendTo(toServer, later));
        Require(capture(server) == laterAck, "Buffered duplicate was not acknowledged.");
        Check(relay.SendTo(toClient, laterAck));
        Check(client.Send({}));
        const auto ordinary = capture(client);
        Check(relay.SendTo(toServer, ordinary));
        Next(server, now, Event::Data);
        Require(client.GetStats().value().ReliableWindowUsed == 2, "Selective ACK freed a blocked window slot.");

        now += kOptions.RetryInterval;
        Require(capture(client) == first, "Missing message was not retried.");
        Check(relay.SendTo(toServer, first));
        Require(Next(server, now, Event::ReliableData).Payload == std::vector{std::byte{42}}, "Lost queued copy.");
        Require(Next(server, now, Event::ReliableData).Payload.empty(), "Failed to release the buffered message.");
        const auto lostAck = capture(server);
        now += kOptions.RetryInterval;
        Require(capture(client) == first, "Lost ACK did not cause a selective retry.");
        Check(relay.SendTo(toServer, first));
        Require(capture(server) == lostAck && !server.PollEvent(), "Delivered a retransmission twice.");
        const auto retries = client.GetStats().value();
        const auto received = server.GetStats(id).value().Traffic;
        Require(retries.ReliableRetransmissions == 2 && retries.RetransmittedBytes == first.size() * 2 &&
            retries.Traffic.SentPackets - initial.Traffic.SentPackets == 5 &&
            retries.Traffic.SentBytes - initial.Traffic.SentBytes == first.size() * 3 + later.size() + ordinary.size() &&
            received.ReceivedPackets == 6 && received.ReceivedBytes == confirmation.size() + ordinary.size() +
                2 * (first.size() + later.size()) && received.SentBytes == 2 * (laterAck.size() + lostAck.size()),
            "Incorrect retry, duplicate or ACK accounting.");
        Check(relay.SendTo(toClient, lostAck));
        WaitUntil([&]()
        {
            Check(client.Tick(now));
            return client.GetStats().value().ReliableWindowUsed == 0;
        });
        const auto beforeClose = client.GetTraffic();
        Check(client.Disconnect());
        Next(client, now, Event::Disconnected, Reason::Local);
        Check(relay.SendTo(toServer, capture(client)));
        Next(server, now, Event::Disconnected, Reason::Remote);
        Require(!client.GetStats() && !server.GetStats(id) && client.GetTraffic().SentPackets == beforeClose.SentPackets + 1,
            "Disconnect retained peer stats or lost socket totals.");

        Check(client.Connect(relay.GetLocalEndpoint()));
        Check(relay.SendTo(toServer, capture(client)));
        Check(relay.SendTo(toClient, capture(server)));
        Check(relay.SendTo(toServer, capture(client)));
        const auto second = Next(server, now, Event::ConnectionRequested).Id;
        Require(second != id, "Reused stale ID.");
        Check(server.Accept(second));
        Check(relay.SendTo(toClient, capture(server)));
        Next(client, now, Event::Connected);

        // Lose the confirmation. Reliable traffic can also confirm the welcome.
        capture(client);
        Check(client.SendReliable({}));
        const auto current = capture(client);
        const auto beforeStale = server.GetTraffic();
        Check(relay.SendTo(toServer, first));
        Check(relay.SendTo(toServer, std::span(current).first(current.size() - 1)));
        Check(relay.SendTo(toServer, current));
        Require(Next(server, now, Event::Connected).Id == second, "Failed to confirm the new connection.");
        Require(Next(server, now, Event::ReliableData).Payload.empty(), "Stale reliable data crossed sessions.");
        Require(client.GetStats().value().ReliableRetransmissions == 0 &&
            server.GetStats(second).value().Traffic.ReceivedBytes == current.size() &&
            server.GetTraffic().ReceivedBytes - beforeStale.ReceivedBytes == first.size() + 2 * current.size() - 1,
            "Stale or truncated traffic attributed to the new connection.");
        const auto ack = capture(server);

        // Neither a stale ACK nor a malformed ACK may clear the new session's deadline.
        auto malformed = ack;
        malformed.push_back(std::byte{});
        Check(relay.SendTo(toClient, malformed));
        Check(relay.SendTo(toClient, lostAck));
        now += kOptions.Timeout / 2;
        Check(server.Send(second, {}));
        Check(relay.SendTo(toClient, capture(server)));
        Next(client, now, Event::Data);

        UdpSocket unrelated(kLocal);
        Check(unrelated.SendTo(toServer, current));
        Check(relay.SendTo(toServer, first));
        Check(relay.SendTo(toServer, current));
        Check(relay.SendTo(toServer, std::span(current).first(10)));
        Check(server.Tick(now));
        now += kOptions.Timeout / 2;
        Next(server, now, Event::Disconnected, Reason::Timeout);
        Next(client, now, Event::Disconnected, Reason::Timeout);
    }
}

int RunUdpSessionTests()
{
    TestAdmission();
    TestSimulator();
    TestRetries();
    return 0;
}

#if !defined(LIBE_TEST_SUITE)
int main()
{
    return RunUdpSessionTests();
}
#endif
