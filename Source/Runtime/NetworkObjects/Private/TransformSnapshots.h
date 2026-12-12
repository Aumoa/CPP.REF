#pragma once

#include "NetworkObjects.h"

namespace libe::network
{
    using Milliseconds = std::chrono::milliseconds;

    // Message ID, action and server time. A peer may receive a prefix of the sorted records.
    struct TransformBatch
    {
        static constexpr size_t kHeaderBytes = sizeof(uint16_t) + sizeof(uint8_t) + sizeof(int64_t);
        static constexpr size_t kRecordBytes = sizeof(NetworkId) + sizeof(uint32_t) + 10 * sizeof(float);
        static constexpr size_t kCapacity = (UdpSessionOptions::kMaxPayload - kHeaderBytes) / kRecordBytes;

        Milliseconds Time{};
        std::array<NetworkTransform, kCapacity> Records;
        size_t Count = 0;

        static bool ValidateAndNormalize(std::span<NetworkTransform> records);
        static size_t Encode(std::span<std::byte> buffer, Milliseconds time, std::span<NetworkTransform> records);
        bool Decode(std::span<const std::byte> payload);
    };

    class TransformHistory final
    {
    public:
        void Push(Milliseconds time, const NetworkTransform& record) noexcept;
        Transformf Sample(Milliseconds time) const;

    private:
        struct SamplePoint
        {
            Milliseconds Time;
            Transformf Value;
            uint32_t Continuity;
        };

        std::array<SamplePoint, 32> m_samples;
        size_t m_next = 0;
        size_t m_count = 0;
    };
}
