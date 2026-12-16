#pragma once

#include "NativeGameApi.h"
#include "Asset.h"
#include "Transform.h"
#include <cstdint>
#include <span>
#include <vector>
#include "Skeleton.generated.h"

namespace libe
{
    struct SkeletonNode
    {
        int32_t Parent;
        std::u8string Name;
        Transformf LocalPose;
    };

    LIBE_BEGIN_HOST_API
    LIBECLASS()
    class ASSETS_API Skeleton final : public Asset
    {
        GENERATED_BODY()

    public:
        Skeleton(std::string guid, std::u8string name, std::vector<SkeletonNode> nodes);

        std::u8string_view GetName() const noexcept;
        std::span<const SkeletonNode> GetNodes() const noexcept;
        std::span<const Matrix4x4f> GetReferenceToModel() const noexcept;
        void BuildModelPose(std::span<const Transformf> localPose, std::span<Matrix4x4f> modelPose) const;

    private:
        std::u8string m_name;
        std::vector<SkeletonNode> m_nodes;
        std::vector<Matrix4x4f> m_referenceToModel;
    };
    LIBE_END_HOST_API
}
