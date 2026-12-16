#pragma once

#include "Asset.h"
#include "NativeGameApi.h"
#include "Skeleton.h"
#include "WeakPtr.h"
#include <vector>
#include "AnimationClip.generated.h"

namespace libe
{
    template<std::size_t Size>
    struct AnimationKey
    {
        float Time;
        Vector<float, Size> Value;
        Vector<float, Size> InSlope;
        Vector<float, Size> OutSlope;
    };

    struct AnimationTrack
    {
        uint32_t Node;
        std::vector<AnimationKey<3>> Positions;
        std::vector<AnimationKey<4>> Rotations;
        std::vector<AnimationKey<3>> Scales;
    };

    LIBE_BEGIN_HOST_API
    LIBECLASS()
    class ASSETS_API AnimationClip final : public Asset
    {
        GENERATED_BODY()

    public:
        AnimationClip(std::string guid, std::u8string name, std::string skeletonGuid, float duration, bool loop,
            std::vector<AnimationTrack> tracks);

        std::u8string_view GetName() const noexcept;
        std::string_view GetSkeletonGuid() const noexcept;
        float GetDuration() const noexcept;
        bool IsLooping() const noexcept;

        // Time is in seconds. Consume the borrowed owner-thread pose before requesting another sample.
        std::span<const Transformf> SampleLocalPose(const Skeleton& skeleton, float time) const;
        std::span<const Matrix4x4f> SampleModelPose(const Skeleton& skeleton, float time) const;

    private:
        std::u8string m_name;
        std::string m_skeletonGuid;
        float m_duration;
        bool m_loop;
        std::vector<AnimationTrack> m_tracks;
        mutable WeakPtr<const Skeleton> m_sampledSkeleton;
        mutable float m_sampledTime = 0.0f;
        mutable bool m_hasSampledModelPose = false;
        mutable std::vector<Transformf> m_sampledLocalPose;
        mutable std::vector<Matrix4x4f> m_sampledPose;
    };
    LIBE_END_HOST_API
}
