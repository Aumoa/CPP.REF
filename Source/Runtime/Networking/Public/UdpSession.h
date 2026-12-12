#pragma once

#include "UdpSocket.h"
#include <chrono>
#include <optional>
#include <vector>

namespace libe
{
    using UdpConnectionId = uint64_t;

    struct UdpSessionOptions
    {
        static constexpr size_t kMaxPayload = 1176;
        static constexpr size_t kMaxReliablePayload = kMaxPayload - sizeof(uint64_t);
        static constexpr size_t kReliableWindow = 16;

        uint16_t ProtocolVersion = 1;
        std::chrono::milliseconds RetryInterval{250};
        std::chrono::milliseconds KeepAliveInterval{1000};
        std::chrono::milliseconds Timeout{10000};
    };

    // Bytes include session framing and exclude UDP/IP headers.
    struct UdpTrafficStats
    {
        uint64_t SentPackets = 0;
        uint64_t SentBytes = 0;
        uint64_t ReceivedPackets = 0;
        uint64_t ReceivedBytes = 0;
    };

    struct UdpConnectionStats
    {
        UdpTrafficStats Traffic;
        // Successful repeat sends are already included in Traffic.
        uint64_t ReliableRetransmissions = 0;
        uint64_t RetransmittedBytes = 0;
        // Includes acknowledged slots waiting on an earlier gap.
        size_t ReliableWindowUsed = 0;
    };

    enum class UdpEventType
    {
        ConnectionRequested,
        Connected,
        Data,
        Disconnected,
        ReliableData,
    };

    enum class UdpDisconnectReason
    {
        None,
        Local,
        Remote,
        Rejected,
        ServerFull,
        IncompatibleProtocol,
        Timeout,
    };

    struct UdpEvent
    {
        UdpEventType Type;
        UdpConnectionId Id;
        Ipv4Endpoint Peer;
        UdpDisconnectReason Reason = UdpDisconnectReason::None;
        std::vector<std::byte> Payload = {};
    };

    // Owns one nonblocking socket. Drain PollEvent after each Tick on the owning thread.
    class UdpServer final
    {
    public:
        LIBE_GAME_API explicit UdpServer(Ipv4Endpoint local, size_t maxConnections, UdpSessionOptions options = {});
        LIBE_GAME_API ~UdpServer() noexcept;
        UdpServer(const UdpServer&) = delete;
        UdpServer& operator=(const UdpServer&) = delete;

        [[nodiscard]] LIBE_GAME_API Ipv4Endpoint GetLocalEndpoint() const noexcept;
        // Socket totals survive disconnects. Per-peer stats exist only while connected.
        [[nodiscard]] LIBE_GAME_API UdpTrafficStats GetTraffic() const noexcept;
        [[nodiscard]] LIBE_GAME_API std::optional<UdpConnectionStats> GetStats(UdpConnectionId id) const noexcept;
        [[nodiscard]] LIBE_GAME_API std::error_code Tick(
            std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());
        [[nodiscard]] LIBE_GAME_API std::optional<UdpEvent> PollEvent();

        // Only a pending ConnectionRequested can be decided. Wait for Connected before sending.
        [[nodiscard]] LIBE_GAME_API std::error_code Accept(UdpConnectionId id);
        [[nodiscard]] LIBE_GAME_API std::error_code Reject(UdpConnectionId id);
        [[nodiscard]] LIBE_GAME_API std::error_code Send(UdpConnectionId id, std::span<const std::byte> bytes);
        // Copies into the peer's ordered window for Tick. A full window returns operation_would_block.
        [[nodiscard]] LIBE_GAME_API std::error_code SendReliable(UdpConnectionId id, std::span<const std::byte> bytes);
        [[nodiscard]] LIBE_GAME_API std::error_code Disconnect(UdpConnectionId id);

    private:
        struct State;
        std::unique_ptr<State> m_state;
    };

    // One connection attempt at a time. Connect copies the request and starts on the next Tick.
    class UdpClient final
    {
    public:
        LIBE_GAME_API explicit UdpClient(Ipv4Endpoint local, UdpSessionOptions options = {});
        LIBE_GAME_API ~UdpClient() noexcept;
        UdpClient(const UdpClient&) = delete;
        UdpClient& operator=(const UdpClient&) = delete;

        [[nodiscard]] LIBE_GAME_API Ipv4Endpoint GetLocalEndpoint() const noexcept;
        // Socket totals include all attempts. Per-peer stats reset on reconnect.
        [[nodiscard]] LIBE_GAME_API UdpTrafficStats GetTraffic() const noexcept;
        [[nodiscard]] LIBE_GAME_API std::optional<UdpConnectionStats> GetStats() const noexcept;
        [[nodiscard]] LIBE_GAME_API std::error_code Tick(
            std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());
        [[nodiscard]] LIBE_GAME_API std::optional<UdpEvent> PollEvent();

        [[nodiscard]] LIBE_GAME_API std::error_code Connect(Ipv4Endpoint server, std::span<const std::byte> request = {});
        [[nodiscard]] LIBE_GAME_API std::error_code Send(std::span<const std::byte> bytes);
        // Copies into the ordered window for Tick. A full window returns operation_would_block.
        [[nodiscard]] LIBE_GAME_API std::error_code SendReliable(std::span<const std::byte> bytes);
        [[nodiscard]] LIBE_GAME_API std::error_code Disconnect();

    private:
        struct State;
        std::unique_ptr<State> m_state;
    };
}
