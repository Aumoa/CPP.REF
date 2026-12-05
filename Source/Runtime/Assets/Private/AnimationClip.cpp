#include "AnimationClip.h"
#include "SharedRef.h"
#include <algorithm>
#include <utility>

namespace libe
{
    namespace
    {
        template<std::size_t Size>
        Vector<float, Size> SampleChannel(const std::vector<AnimationKey<Size>>& keys, float time)
        {
            if (time <= keys.front().Time)
            {
                return keys.front().Value;
            }
            if (time >= keys.back().Time)
            {
                return keys.back().Value;
            }

            const auto right = std::ranges::upper_bound(keys, time, {}, &AnimationKey<Size>::Time);
            const auto& a = *(right - 1);
            const auto& b = *right;
            const float interval = b.Time - a.Time;
            const float t = (time - a.Time) / interval;
            const float t2 = t * t;
            const float t3 = t2 * t;
            return a.Value * (2 * t3 - 3 * t2 + 1) + a.OutSlope * ((t3 - 2 * t2 + t) * interval) +
                b.Value * (-2 * t3 + 3 * t2) + b.InSlope * ((t3 - t2) * interval);
        }
    }

    AnimationClip::AnimationClip(std::string guid, std::u8string name, std::string skeletonGuid, float duration,
        bool loop, std::vector<AnimationTrack> tracks)
        : Asset(std::move(guid))
        , m_name(std::move(name))
        , m_skeletonGuid(std::move(skeletonGuid))
        , m_duration(duration)
        , m_loop(loop)
        , m_tracks(std::move(tracks))
    {
    }

    std::u8string_view AnimationClip::GetName() const noexcept
    {
        return m_name;
    }

    std::string_view AnimationClip::GetSkeletonGuid() const noexcept
    {
        return m_skeletonGuid;
    }

    float AnimationClip::GetDuration() const noexcept
    {
        return m_duration;
    }

    bool AnimationClip::IsLooping() const noexcept
    {
        return m_loop;
    }

    std::span<const Transformf> AnimationClip::SampleLocalPose(const Skeleton& skeleton, float time) const
    {
        check(skeleton.GetGuid() == m_skeletonGuid);
        if (time == m_sampledTime && m_sampledSkeleton.Lock().Get() == &skeleton)
        {
            return m_sampledLocalPose;
        }

        m_sampledSkeleton = nullptr;
        m_hasSampledModelPose = false;
        const auto nodes = skeleton.GetNodes();
        m_sampledLocalPose.resize(nodes.size());
        auto track = m_tracks.begin();
        for (std::size_t index = 0; index < nodes.size(); ++index)
        {
            const auto& node = nodes[index];
            auto local = node.LocalPose;
            if (track != m_tracks.end() && track->Node == index)
            {
                if (!track->Positions.empty())
                {
                    local.Position = SampleChannel(track->Positions, time);
                }
                if (!track->Rotations.empty())
                {
                    const auto rotation = SampleChannel(track->Rotations, time);
                    if (rotation.LengthSquared() > 0.0f)
                    {
                        local.Rotation = Quaternionf(Vector3f(rotation[0], rotation[1], rotation[2]), rotation[3]);
                    }
                }
                if (!track->Scales.empty())
                {
                    local.Scale = SampleChannel(track->Scales, time);
                }
                ++track;
            }
            m_sampledLocalPose[index] = local;
        }
        m_sampledSkeleton = skeleton.AsRef();
        m_sampledTime = time;
        return m_sampledLocalPose;
    }

    std::span<const Matrix4x4f> AnimationClip::SampleModelPose(const Skeleton& skeleton, float time) const
    {
        const auto local = SampleLocalPose(skeleton, time);
        if (!m_hasSampledModelPose)
        {
            m_sampledPose.resize(local.size());
            skeleton.BuildModelPose(local, m_sampledPose);
            m_hasSampledModelPose = true;
        }
        return m_sampledPose;
    }
}
