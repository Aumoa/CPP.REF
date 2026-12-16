#pragma once

#include "NativeGameApi.h"
#include "Archive.h"
#include "UdpSession.h"
#include <algorithm>
#include <functional>

namespace libe
{
    namespace udp
    {
        // Keep the concrete archive backends on the engine side of the native game DLL boundary.
        NETWORKING_API size_t EncodeMessage(std::span<std::byte> buffer, uint16_t id,
            const std::function<void(Archive&)>& serialize);
        NETWORKING_API bool DecodeMessage(std::span<const std::byte> body,
            const std::function<void(Archive&)>& serialize);

        // Let replication account for the actual encoded payload at the same send boundary.
        template<class Message, class Sender>
        std::error_code SendMessageTo(Message& message, Sender send)
        {
            constexpr size_t limit = Message::kReliable
                ? UdpSessionOptions::kMaxReliablePayload
                : UdpSessionOptions::kMaxPayload;
            std::array<std::byte, limit> buffer;
            const auto size = EncodeMessage(buffer, Message::kMessageId, [&](Archive& archive)
            {
                message.Serialize(archive);
            });
            if (size == 0)
            {
                return std::make_error_code(std::errc::message_size);
            }
            return send(std::span(buffer).first(size));
        }
    }

    // An explicit set of allowed message types, typically one set per direction.
    template<class... Messages>
    class UdpMessages final
    {
        static_assert(sizeof...(Messages) > 0);
        static_assert((std::same_as<decltype(Messages::kMessageId), const uint16_t> && ...));
        static_assert((std::same_as<decltype(Messages::kReliable), const bool> && ...));
        static_assert([]
        {
            std::array ids = {Messages::kMessageId...};
            std::ranges::sort(ids);
            return std::ranges::adjacent_find(ids) == ids.end();
        }(), "UDP message IDs must be unique within a message set.");

        template<class Message>
        static constexpr bool kContains = (std::same_as<Message, Messages> || ...);

    public:
        template<class Message> requires kContains<Message>
        [[nodiscard]] static std::error_code Send(UdpClient& client, Message message)
        {
            return udp::SendMessageTo(message, [&](std::span<const std::byte> bytes)
            {
                return Message::kReliable ? client.SendReliable(bytes) : client.Send(bytes);
            });
        }

        template<class Message> requires kContains<Message>
        [[nodiscard]] static std::error_code Send(UdpServer& server, UdpConnectionId id, Message message)
        {
            return udp::SendMessageTo(message, [&](std::span<const std::byte> bytes)
            {
                return Message::kReliable ? server.SendReliable(id, bytes) : server.Send(id, bytes);
            });
        }

        // Synchronously invoke the handler once on a complete match. Invalid messages return false.
        template<class Handler>
        [[nodiscard]] static bool Dispatch(const UdpEvent& event, Handler&& handler)
        {
            const bool reliable = event.Type == UdpEventType::ReliableData;
            if (!reliable && event.Type != UdpEventType::Data)
            {
                return false;
            }

            const size_t limit = reliable ? UdpSessionOptions::kMaxReliablePayload : UdpSessionOptions::kMaxPayload;
            if (event.Payload.size() < sizeof(uint16_t) || event.Payload.size() > limit)
            {
                return false;
            }

            const auto id = static_cast<uint16_t>((std::to_integer<int>(event.Payload[0]) << 8) |
                std::to_integer<int>(event.Payload[1]));
            const auto body = std::span(event.Payload).subspan(sizeof(uint16_t));
            return ((id == Messages::kMessageId && reliable == Messages::kReliable &&
                Deliver<Messages>(event.Id, body, std::forward<Handler>(handler))) || ...);
        }

    private:
        template<class Message, class Handler>
        static bool Deliver(UdpConnectionId id, std::span<const std::byte> body, Handler&& handler)
        {
            Message message{};
            if (!udp::DecodeMessage(body, [&](Archive& archive)
            {
                message.Serialize(archive);
            }))
            {
                return false;
            }

            std::invoke(std::forward<Handler>(handler), id, std::move(message));
            return true;
        }
    };
}
