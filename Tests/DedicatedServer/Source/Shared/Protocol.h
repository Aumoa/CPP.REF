#pragma once

#include "NetworkObjects.h"
#include <charconv>
#include <stdexcept>
#include <string_view>

namespace probe
{
    struct Revision
    {
        static constexpr uint16_t kFieldId = 1;
        uint32_t Value = 0;

        void Serialize(libe::Archive& archive)
        {
            archive << Value;
        }
    };

    // Sent after seeing the matching reliable field and movement across two ticks.
    struct Observed
    {
        static constexpr uint16_t kMessageId = 1;
        static constexpr bool kReliable = true;
        libe::NetworkId Id;
        uint32_t Value;

        void Serialize(libe::Archive& archive)
        {
            archive << Id << Value;
        }
    };

    using Reports = libe::UdpMessages<Observed>;

    inline void Require(bool condition, const char* diagnostic)
    {
        if (!condition)
        {
            throw std::runtime_error(diagnostic);
        }
    }

    inline void Check(std::error_code error)
    {
        if (error)
        {
            throw std::system_error(error);
        }
    }

    inline uint16_t ParsePort(std::string_view text)
    {
        uint16_t port = 0;
        const auto end = text.data() + text.size();
        const auto result = std::from_chars(text.data(), end, port);
        Require(result.ec == std::errc{} && result.ptr == end, "Invalid server port.");
        return port;
    }

    // The replacement starts at zero even when it reuses the same network ID.
    inline constexpr auto kOldServerTime = std::chrono::hours(1);
}
