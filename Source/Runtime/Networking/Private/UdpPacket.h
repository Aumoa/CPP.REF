#pragma once

#include "UdpSession.h"
#include <algorithm>

namespace libe::udp
{
    enum class Kind : uint8_t
    {
        Hello = 1,
        Challenge,
        Join,
        Welcome,
        Rejected,
        Full,
        Incompatible,
        Heartbeat,
        Data,
        Close,
        ReliableData,
        Ack,
    };

    constexpr bool HasSequence(Kind type)
    {
        return type == Kind::ReliableData || type == Kind::Ack;
    }

    struct Packet
    {
        Kind Type;
        uint16_t Version;
        uint64_t Attempt;
        UdpConnectionId Id;
        std::span<const std::byte> Payload = {};
        uint64_t Sequence = 0;
        size_t ReceivedBytes = 0;
    };

    // Fixed network byte order. Never copy a native struct onto the wire.
    constexpr size_t kHeaderSize = 24;
    constexpr std::array kPrefix = {std::byte{'L'}, std::byte{'I'}, std::byte{'B'}, std::byte{'E'}, std::byte{2}};
    using Buffer = std::array<std::byte, kHeaderSize + UdpSessionOptions::kMaxPayload>;

    inline void Write64(std::span<std::byte, 8> bytes, uint64_t value)
    {
        for (auto& byte : bytes)
        {
            byte = static_cast<std::byte>(value >> 56);
            value <<= 8;
        }
    }

    inline uint64_t Read64(std::span<const std::byte, 8> bytes)
    {
        uint64_t value = 0;
        for (const auto byte : bytes)
        {
            value = (value << 8) | std::to_integer<uint8_t>(byte);
        }
        return value;
    }

    inline std::span<const std::byte> Encode(Buffer& buffer, const Packet& packet)
    {
        std::ranges::copy(kPrefix, buffer.begin());
        buffer[5] = static_cast<std::byte>(packet.Type);
        buffer[6] = static_cast<std::byte>(packet.Version >> 8);
        buffer[7] = static_cast<std::byte>(packet.Version & 0xff);
        Write64(std::span(buffer).subspan<8, 8>(), packet.Attempt);
        Write64(std::span(buffer).subspan<16, 8>(), packet.Id);

        size_t offset = kHeaderSize;
        if (HasSequence(packet.Type))
        {
            Write64(std::span(buffer).subspan<kHeaderSize, 8>(), packet.Sequence);
            offset += sizeof(packet.Sequence);
        }
        std::ranges::copy(packet.Payload, buffer.begin() + offset);
        return std::span(buffer).first(offset + packet.Payload.size());
    }

    inline std::optional<Packet> Decode(std::span<const std::byte> bytes)
    {
        if (bytes.size() < kHeaderSize || !std::ranges::equal(bytes.first(kPrefix.size()), kPrefix))
        {
            return std::nullopt;
        }

        Packet packet
        {
            .Type = static_cast<Kind>(bytes[5]),
            .Version = static_cast<uint16_t>((std::to_integer<int>(bytes[6]) << 8) | std::to_integer<int>(bytes[7])),
            .Attempt = Read64(bytes.subspan<8, 8>()),
            .Id = Read64(bytes.subspan<16, 8>()),
            .Payload = bytes.subspan(kHeaderSize),
            .ReceivedBytes = bytes.size(),
        };
        if (HasSequence(packet.Type))
        {
            if (packet.Payload.size() < sizeof(packet.Sequence))
            {
                return std::nullopt;
            }
            packet.Sequence = Read64(packet.Payload.first<8>());
            packet.Payload = packet.Payload.subspan<8>();
        }

        const bool hasNoId = packet.Type == Kind::Hello || packet.Type == Kind::Full || packet.Type == Kind::Incompatible;
        const bool allowsPayload = packet.Type == Kind::Data || packet.Type == Kind::Join ||
            packet.Type == Kind::ReliableData;
        if (packet.Type < Kind::Hello || packet.Type > Kind::Ack || packet.Attempt == 0 ||
            (packet.Id == 0) != hasNoId ||
            (!packet.Payload.empty() && !allowsPayload))
        {
            return std::nullopt;
        }
        return packet;
    }
}
