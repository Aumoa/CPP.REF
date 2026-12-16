#pragma once

#include "MeshAsset.h"
#include "NativeGameApi.h"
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

    struct SkinJointBounds
    {
        Vector3f Minimum;
        Vector3f Maximum;
        bool HasVertices = false;
    };

    // Per-instance identity for render resources. Both assets here are immutable, thread-safe data.
    struct MeshDeformationSource
    {
        std::shared_ptr<const MeshGeometry> BindGeometry;
        std::shared_ptr<const SkeletalMeshData> Skin;
    };

    struct MeshDeformation
    {
        std::vector<Matrix4x4f> Palette;
        Vector3f Minimum;
        Vector3f Maximum;
        uint64_t Revision = 0;
    };

    LIBE_BEGIN_HOST_API
    LIBECLASS()
    class ASSETS_API SkeletalMesh final : public MeshAsset
    {
        GENERATED_BODY()

    public:
        SkeletalMesh(std::string guid, std::u8string name, const SharedRef<Skeleton>& skeleton, SkeletalMeshData data);

        std::u8string_view GetName() const noexcept;
        const Skeleton& GetSkeleton() const;
        const SkeletalMeshData& GetData() const noexcept;
        const std::shared_ptr<const SkeletalMeshData>& GetSkinData() const noexcept;
        std::span<const SkinJointBounds> GetJointBounds() const noexcept;
        const std::shared_ptr<const MeshGeometry>& GetBindPoseGeometry() const noexcept;

    private:
        std::u8string m_name;
        SharedRef<Skeleton> m_skeleton;
        std::shared_ptr<const SkeletalMeshData> m_data;
        std::vector<SkinJointBounds> m_jointBounds;
        std::shared_ptr<const MeshGeometry> m_bindPose;
    };
    LIBE_END_HOST_API
}
