#pragma once

#include "Asset.h"
#include "Skeleton.h"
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

    LIBECLASS()
    class AnimationClip final : public Asset
    {
        GENERATED_BODY()

    public:
        AnimationClip(std::string guid, std::u8string name, std::string skeletonGuid, float duration, bool loop,
            std::vector<AnimationTrack> tracks);

        std::u8string_view GetName() const noexcept;
        std::string_view GetSkeletonGuid() const noexcept;
        float GetDuration() const noexcept;
        bool IsLooping() const noexcept;

        // Time is in seconds. Use the matching skeleton and provide one matrix per node.
        void SampleModelPose(const Skeleton& skeleton, float time, std::span<Matrix4x4f> pose) const;

    private:
        std::u8string m_name;
        std::string m_skeletonGuid;
        float m_duration;
        bool m_loop;
        std::vector<AnimationTrack> m_tracks;
    };
}
