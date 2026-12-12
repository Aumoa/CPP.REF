#pragma once

#include "NetworkObjects.h"

namespace libe::network
{
    using Milliseconds = std::chrono::milliseconds;

    // Each recipient gets a dense batch of the records in its current view.
    struct TransformBatch
    {
        static constexpr size_t kHeaderBytes = sizeof(uint16_t) + sizeof(uint8_t) + sizeof(int64_t);
        static constexpr size_t kRecordBytes = sizeof(NetworkId) + sizeof(uint64_t) + sizeof(uint32_t) + 10 * sizeof(float);
        static constexpr size_t kCapacity = (UdpSessionOptions::kMaxPayload - kHeaderBytes) / kRecordBytes;

        Milliseconds Time{};
        std::array<NetworkTransform, kCapacity> Records;
        std::array<uint64_t, kCapacity> Generations;
        size_t Count = 0;

        static bool ValidateAndNormalize(std::span<NetworkTransform> records);
        size_t Encode(std::span<std::byte> buffer);
        bool Decode(std::span<const std::byte> payload);
    };

    struct DormantTransform
    {
        static constexpr uint16_t kMessageId = kNetworkObjectMessageId;
        static constexpr bool kReliable = true;
        static constexpr uint8_t kAction = 10;

        NetworkTransform Record{};
        uint64_t Generation = 0;
        Milliseconds Time{};

        void Serialize(Archive& archive);
    };

    class TransformHistory final
    {
    public:
        void Push(Milliseconds time, const NetworkTransform& record, bool dormant) noexcept;
        Transformf Sample(Milliseconds time) const;

    private:
        struct SamplePoint
        {
            Milliseconds Time;
            Transformf Value;
            uint32_t Continuity;
            bool Dormant;
        };

        std::array<SamplePoint, 32> m_samples;
        size_t m_next = 0;
        size_t m_count = 0;
    };
}
