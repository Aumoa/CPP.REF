#pragma once

#include "MeshAsset.h"
#include "SharedRef.h"
#include "Skeleton.h"
#include <array>
#include <memory>
#include "SkeletalMesh.generated.h"

namespace libe
{
    struct SkeletalMeshJoint
    {
        uint32_t Node;
        Matrix4x4f InverseBind;
    };

    struct SkeletalMeshInfluences
    {
        std::array<uint32_t, 4> Joints;
        Vector4f Weights;
    };

    struct SkeletalMeshSection
    {
        uint32_t FirstIndex;
        uint32_t IndexCount;
        uint32_t MaterialSlot;
    };

    struct SkeletalMeshData
    {
        uint32_t MeshNode;
        MeshGeometry Geometry;
        std::vector<Vector4f> Tangents;
        std::vector<SkeletalMeshInfluences> Influences;
        std::vector<SkeletalMeshJoint> Joints;
        std::vector<SkeletalMeshSection> Sections;
    };

    LIBECLASS()
    class SkeletalMesh final : public MeshAsset
    {
        GENERATED_BODY()

    public:
        SkeletalMesh(std::string guid, std::u8string name, const SharedRef<Skeleton>& skeleton, SkeletalMeshData data);

        std::u8string_view GetName() const noexcept;
        const Skeleton& GetSkeleton() const;
        const SkeletalMeshData& GetData() const noexcept;
        const std::shared_ptr<const MeshGeometry>& GetBindPoseGeometry() const noexcept;

    private:
        std::u8string m_name;
        SharedRef<Skeleton> m_skeleton;
        SkeletalMeshData m_data;
        std::shared_ptr<const MeshGeometry> m_bindPose;
    };
}
