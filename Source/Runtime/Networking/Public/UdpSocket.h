#pragma once

#include "NativeGameApi.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <system_error>

namespace libe
{
    struct Ipv4Endpoint
    {
        // Address octets in written order, port in host byte order.
        std::array<uint8_t, 4> Address = {};
        uint16_t Port = 0;

        static constexpr Ipv4Endpoint Loopback(uint16_t port) noexcept
        {
            return Ipv4Endpoint
            {
                .Address = {127, 0, 0, 1},
                .Port = port,
            };
        }

        static constexpr Ipv4Endpoint Any(uint16_t port) noexcept
        {
            return Ipv4Endpoint
            {
                .Port = port,
            };
        }

        bool operator==(const Ipv4Endpoint&) const noexcept = default;
    };

    struct UdpReceiveResult
    {
        std::error_code Error = {};
        Ipv4Endpoint Sender = {};
        size_t Size = 0;
    };

    // One caller-owned, nonblocking IPv4 socket. Serialize access with destruction.
    class UdpSocket final
    {
    public:
        // Binds immediately. Port zero requests an ephemeral port. Throws std::system_error on failure.
        LIBE_GAME_API explicit UdpSocket(Ipv4Endpoint local);
        LIBE_GAME_API ~UdpSocket() noexcept;
        UdpSocket(const UdpSocket&) = delete;
        UdpSocket& operator=(const UdpSocket&) = delete;

        [[nodiscard]] LIBE_GAME_API Ipv4Endpoint GetLocalEndpoint() const noexcept;
        [[nodiscard]] LIBE_GAME_API std::error_code SendTo(Ipv4Endpoint peer, std::span<const std::byte> bytes) noexcept;

        // operation_would_block means no packet. message_size consumes and discards a truncated packet.
        // Only on success are Sender and the first Size bytes valid. Size may be zero.
        [[nodiscard]] LIBE_GAME_API UdpReceiveResult ReceiveFrom(std::span<std::byte> buffer) noexcept;

    private:
        struct State;
        std::unique_ptr<State> m_state;
    };
}
