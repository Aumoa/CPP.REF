#pragma once

#include "NetworkObjects.h"
#include <stdexcept>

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
}
