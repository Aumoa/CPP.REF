#include "TransformSnapshots.h"
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>

namespace libe::network
{
    namespace
    {
        constexpr uint8_t kTransformAction = 9;

        template<class Integer>
        bool Quantize(float value, float step, Integer& result)
        {
            const double units = std::round(static_cast<double>(value) / step);
            if (units < std::numeric_limits<Integer>::min() || units > std::numeric_limits<Integer>::max() ||
                std::abs(units * step) > std::numeric_limits<float>::max())
            {
                return false;
            }
            result = static_cast<Integer>(units);
            return true;
        }

        template<class Integer>
        bool Expand(Integer units, float step, float& result)
        {
            const double value = static_cast<double>(units) * step;
            if (std::abs(value) > std::numeric_limits<float>::max())
            {
                return false;
            }
            result = static_cast<float>(value);
            return true;
        }

        // Omit the largest absolute component. The other three lie in [-1/sqrt(2), 1/sqrt(2)].
        constexpr int kRotationBias = 16383;
        constexpr double kRotationScale = kRotationBias * std::numbers::sqrt2;

        std::array<uint16_t, 3> PackRotation(const Quaternionf& rotation)
        {
            const std::array components = {rotation.Vector_[0], rotation.Vector_[1], rotation.Vector_[2], rotation.W};
            size_t largest = 0;
            for (size_t i = 1; i < components.size(); ++i)
            {
                if (std::abs(components[i]) > std::abs(components[largest]))
                {
                    largest = i;
                }
            }

            // q and -q represent the same rotation. Always reconstruct a positive omitted component.
            const double scale = components[largest] < 0 ? -kRotationScale : kRotationScale;
            std::array<uint16_t, 3> words;
            size_t next = 0;
            for (size_t i = 0; i < components.size(); ++i)
            {
                if (i != largest)
                {
                    words[next++] = static_cast<uint16_t>(std::round(components[i] * scale) + kRotationBias);
                }
            }
            words[0] |= static_cast<uint16_t>((largest & 1) << 15);
            words[1] |= static_cast<uint16_t>((largest >> 1) << 15);
            return words;
        }

        bool UnpackRotation(const std::array<uint16_t, 3>& words, Quaternionf& rotation)
        {
            const size_t largest = (words[0] >> 15) | ((words[1] >> 15) << 1);
            std::array<float, 4> components{};
            double remaining = 1;
            size_t next = 0;
            for (size_t i = 0; i < components.size(); ++i)
            {
                if (i == largest)
                {
                    continue;
                }
                const int code = words[next++] & 0x7fff;
                if (code > 2 * kRotationBias)
                {
                    return false;
                }
                const double value = (code - kRotationBias) / kRotationScale;
                components[i] = static_cast<float>(value);
                remaining -= value * value;
            }
            if ((words[2] & 0x8000) != 0 || remaining <= 0)
            {
                return false;
            }
            const double omitted = std::sqrt(remaining);
            // Allow rounding near ties, but reject an impossible choice of largest component.
            for (const float component : components)
            {
                if (std::abs(component) > omitted + 3 / kRotationScale)
                {
                    return false;
                }
            }
            components[largest] = static_cast<float>(omitted);
            rotation = Quaternionf(components[0], components[1], components[2], components[3]);
            return true;
        }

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

    std::optional<QuantizedPose> QuantizedPose::Pack(const Transformf& value, TransformQuantization steps)
    {
        QuantizedPose pose;
        for (size_t i = 0; i < 3; ++i)
        {
            if (!Quantize(value.Position[i], steps.PositionStep, pose.Position[i]) ||
                !Quantize(value.Scale[i], steps.ScaleStep, pose.Scale[i]))
            {
                return std::nullopt;
            }
        }
        pose.Rotation = PackRotation(value.Rotation);
        return pose;
    }

    bool QuantizedPose::Unpack(Transformf& value, TransformQuantization steps) const
    {
        for (size_t i = 0; i < 3; ++i)
        {
            if (!Expand(Position[i], steps.PositionStep, value.Position[i]) ||
                !Expand(Scale[i], steps.ScaleStep, value.Scale[i]))
            {
                return false;
            }
        }
        return UnpackRotation(Rotation, value.Rotation);
    }

    bool QuantizedBatch::ValidSteps(TransformQuantization steps) noexcept
    {
        return steps.PositionStep > 0 && std::isfinite(steps.PositionStep) &&
            steps.ScaleStep > 0 && std::isfinite(steps.ScaleStep);
    }

    void QuantizedBatch::Serialize(Archive& archive)
    {
        uint8_t action = kAction;
        int64_t timeMs = Time.count();
        archive << action << timeMs << Steps.PositionStep << Steps.ScaleStep;
        if (action != kAction || timeMs < 0 || !ValidSteps(Steps))
        {
            throw std::runtime_error("Invalid quantized frame.");
        }
        Time = Milliseconds(timeMs);

        for (auto& record : std::span(Records).first(Count))
        {
            auto& [id, generation, continuity, pose] = record;
            archive << id << generation << continuity
                << pose.Position[0] << pose.Position[1] << pose.Position[2]
                << pose.Rotation[0] << pose.Rotation[1] << pose.Rotation[2]
                << pose.Scale[0] << pose.Scale[1] << pose.Scale[2];
            if (generation == 0)
            {
                throw std::runtime_error("Invalid replica generation.");
            }
        }
    }

    size_t QuantizedBatch::Encode(std::span<std::byte> buffer)
    {
        return udp::EncodeMessage(buffer, kNetworkObjectMessageId, [&](Archive& archive)
        {
            Serialize(archive);
        });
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
        if (payload.size() <= kHeaderBytes || payload.size() > UdpSessionOptions::kMaxPayload)
        {
            return false;
        }
        const auto body = payload.subspan(sizeof(uint16_t));
        if (body.front() == static_cast<std::byte>(QuantizedBatch::kAction))
        {
            if (payload.size() <= QuantizedBatch::kHeaderBytes ||
                (payload.size() - QuantizedBatch::kHeaderBytes) % QuantizedBatch::kRecordBytes != 0)
            {
                return false;
            }
            QuantizedBatch packed;
            packed.Count = (payload.size() - QuantizedBatch::kHeaderBytes) / QuantizedBatch::kRecordBytes;
            if (!udp::DecodeMessage(body, [&](Archive& archive)
            {
                packed.Serialize(archive);
            }))
            {
                return false;
            }
            Time = packed.Time;
            Count = packed.Count;
            for (size_t i = 0; i < Count; ++i)
            {
                const auto& record = packed.Records[i];
                Records[i].Id = record.Id;
                Records[i].Continuity = record.Continuity;
                Generations[i] = record.Generation;
                if (!record.Pose.Unpack(Records[i].Value, packed.Steps))
                {
                    return false;
                }
            }
            return ValidateAndNormalize(std::span(Records).first(Count));
        }
        if ((payload.size() - kHeaderBytes) % kRecordBytes != 0)
        {
            return false;
        }
        Count = (payload.size() - kHeaderBytes) / kRecordBytes;
        auto records = std::span(Records).first(Count);
        return udp::DecodeMessage(body, [&](Archive& archive)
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
