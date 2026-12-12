#include "TransformSnapshots.h"
#include <cmath>
#include <stdexcept>

namespace libe::network
{
    namespace
    {
        constexpr uint8_t kTransformAction = 9;

        void SerializeRecord(Archive& archive, NetworkTransform& record, uint64_t& generation)
        {
            auto& [id, value, continuity] = record;
            auto& position = value.Position;
            auto& rotation = value.Rotation;
            auto& scale = value.Scale;
            archive << id << generation << continuity << position[0] << position[1] << position[2]
                << rotation.Vector_[0] << rotation.Vector_[1] << rotation.Vector_[2] << rotation.W
                << scale[0] << scale[1] << scale[2];
            if (generation == 0)
            {
                throw std::runtime_error("Invalid replica generation.");
            }
        }

        void Serialize(Archive& archive, TransformBatch& batch)
        {
            uint8_t action = kTransformAction;
            int64_t timeMs = batch.Time.count();
            archive << action << timeMs;
            if (action != kTransformAction || timeMs < 0)
            {
                throw std::runtime_error("Invalid transform frame.");
            }
            batch.Time = Milliseconds(timeMs);

            for (size_t i = 0; i < batch.Count; ++i)
            {
                SerializeRecord(archive, batch.Records[i], batch.Generations[i]);
            }
        }

        Vector3f Lerp(const Vector3f& a, const Vector3f& b, float alpha)
        {
            return Vector3f(std::lerp(a[0], b[0], alpha), std::lerp(a[1], b[1], alpha),
                std::lerp(a[2], b[2], alpha));
        }

        Quaternionf Slerp(const Quaternionf& a, const Quaternionf& b, float alpha)
        {
            // Opposite signs represent the same rotation. Follow the shorter arc.
            const float dot = Vector3f::Dot(a.Vector_, b.Vector_) + a.W * b.W;
            const float cosine = std::abs(dot);
            float left = 1.0f - alpha;
            float right = alpha;
            if (cosine < 0.9995f)
            {
                const float angle = std::acos(cosine);
                const float sine = std::sin(angle);
                left = std::sin(left * angle) / sine;
                right = std::sin(right * angle) / sine;
            }
            if (dot < 0.0f)
            {
                right = -right;
            }
            return Quaternionf(a.Vector_ * left + b.Vector_ * right, a.W * left + b.W * right).Normalized();
        }
    }

    bool TransformBatch::ValidateAndNormalize(std::span<NetworkTransform> records)
    {
        NetworkId previous = NetworkId::Invalid;
        for (auto& record : records)
        {
            auto& value = record.Value;
            auto& q = value.Rotation;
            // Accumulate in double so even extreme finite float components can be normalized.
            const Vector4<double> rotation(q.Vector_[0], q.Vector_[1], q.Vector_[2], q.W);
            const double squared = rotation.LengthSquared();
            if (record.Id <= previous || !(squared > 0.0) || !std::isfinite(squared))
            {
                return false;
            }
            for (size_t i = 0; i < 3; ++i)
            {
                if (!std::isfinite(value.Position[i]) || !std::isfinite(value.Scale[i]))
                {
                    return false;
                }
            }
            const auto unit = rotation * (1.0 / std::sqrt(squared));
            q = Quaternionf(static_cast<float>(unit[0]), static_cast<float>(unit[1]),
                static_cast<float>(unit[2]), static_cast<float>(unit[3]));
            previous = record.Id;
        }
        return true;
    }

    size_t TransformBatch::Encode(std::span<std::byte> buffer)
    {
        return udp::EncodeMessage(buffer, kNetworkObjectMessageId, [&](Archive& archive)
        {
            Serialize(archive, *this);
        });
    }

    bool TransformBatch::Decode(std::span<const std::byte> payload)
    {
        // HandleEvent has checked the message ID. Infer the count from complete fixed-width records.
        if (payload.size() <= kHeaderBytes || payload.size() > UdpSessionOptions::kMaxPayload ||
            (payload.size() - kHeaderBytes) % kRecordBytes != 0)
        {
            return false;
        }
        Count = (payload.size() - kHeaderBytes) / kRecordBytes;
        auto records = std::span(Records).first(Count);
        return udp::DecodeMessage(payload.subspan(sizeof(uint16_t)), [&](Archive& archive)
        {
            Serialize(archive, *this);
        }) && ValidateAndNormalize(records);
    }

    void DormantTransform::Serialize(Archive& archive)
    {
        uint8_t action = kAction;
        int64_t timeMs = Time.count();
        archive << action << timeMs;
        SerializeRecord(archive, Record, Generation);
        if (action != kAction || timeMs < 0 ||
            (archive.IsLoading() && !TransformBatch::ValidateAndNormalize(std::span(&Record, 1))))
        {
            throw std::runtime_error("Invalid dormant transform.");
        }
        Time = Milliseconds(timeMs);
    }

    void TransformHistory::Push(Milliseconds time, const NetworkTransform& record, bool dormant) noexcept
    {
        const size_t last = (m_next + m_samples.size() - 1) % m_samples.size();
        if (m_count != 0 && time <= m_samples[last].Time)
        {
            return;
        }
        m_samples[m_next] = SamplePoint{time, record.Value, record.Continuity, dormant};
        m_next = (m_next + 1) % m_samples.size();
        m_count = std::min(m_count + 1, m_samples.size());
    }

    Transformf TransformHistory::Sample(Milliseconds time) const
    {
        // Scan from the newest sample. A short presentation delay usually needs just a few entries.
        size_t index = (m_next + m_samples.size() - 1) % m_samples.size();
        if (time >= m_samples[index].Time)
        {
            return m_samples[index].Value;
        }
        for (size_t i = 1; i < m_count; ++i)
        {
            const auto& after = m_samples[index];
            index = (index + m_samples.size() - 1) % m_samples.size();
            const auto& before = m_samples[index];
            if (time < before.Time)
            {
                continue;
            }
            if (time == before.Time || before.Dormant || before.Continuity != after.Continuity)
            {
                return before.Value;
            }
            const float alpha = static_cast<float>((time - before.Time).count()) /
                static_cast<float>((after.Time - before.Time).count());
            return Transformf
            {
                .Position = Lerp(before.Value.Position, after.Value.Position, alpha),
                .Rotation = Slerp(before.Value.Rotation, after.Value.Rotation, alpha),
                .Scale = Lerp(before.Value.Scale, after.Value.Scale, alpha),
            };
        }
        return m_samples[index].Value;
    }
}
