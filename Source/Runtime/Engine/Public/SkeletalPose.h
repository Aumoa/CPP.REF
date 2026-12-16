#pragma once

#include "NativeGameApi.h"
#include "Skeleton.h"
#include <optional>

namespace libe
{
    struct TwoBoneIkChain
    {
        uint32_t Root;
        uint32_t Middle;
        uint32_t End;
    };

    struct TwoBoneIkTarget
    {
        Vector3f Position;
        Vector3f PolePosition;
        std::optional<Quaternionf> EndRotation;
        float Weight = 1.0f;
    };

    // Per-instance pose borrowed for the duration of a SkeletalMeshComponent post-process call.
    LIBE_BEGIN_HOST_API
    class ENGINE_API SkeletalPose final
    {
    public:
        SkeletalPose(const SkeletalPose&) = delete;
        SkeletalPose& operator=(const SkeletalPose&) = delete;

        std::span<const SkeletonNode> GetNodes() const noexcept;
        Transformf GetLocalTransform(uint32_t node) const;
        Matrix4x4f GetModelTransform(uint32_t node) const;
        void SetLocalTransform(uint32_t node, const Transformf& transform);

        // Model-space target and pole point. The root and middle need positive uniform scale
        // through their ancestors. A rejected solve leaves the pose intact.
        [[nodiscard]] bool SolveTwoBoneIk(const TwoBoneIkChain& chain, const TwoBoneIkTarget& target);

    private:
        friend class SkeletalMeshComponent;

        SkeletalPose(const Skeleton& skeleton, std::span<Transformf> localPose,
            std::span<Matrix4x4f> modelPose) noexcept;

        const Skeleton& m_skeleton;
        std::span<Transformf> m_localPose;
        std::span<Matrix4x4f> m_modelPose;
    };
    LIBE_END_HOST_API
}
