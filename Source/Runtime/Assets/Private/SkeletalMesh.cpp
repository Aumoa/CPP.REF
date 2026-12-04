#include "SkeletalMesh.h"
#include <algorithm>
#include <stdexcept>
#include <utility>

namespace libe
{
    SkeletalMesh::SkeletalMesh(std::string guid, std::u8string name, const SharedRef<Skeleton>& skeleton,
        SkeletalMeshData data)
        : MeshAsset(std::move(guid))
        , m_name(std::move(name))
        , m_skeleton(skeleton)
        , m_data(std::make_shared<const SkeletalMeshData>(std::move(data)))
        , m_jointBounds(m_data->Joints.size())
    {
        const auto nodes = m_skeleton->GetReferenceToModel();
        if (m_data->MeshNode >= nodes.size() || std::ranges::any_of(m_data->Joints, [&](const SkeletalMeshJoint& joint)
        {
            return joint.Node >= nodes.size();
        }))
        {
            throw std::runtime_error("A skeletal mesh node is outside the skeleton.");
        }

        // The undeformed vertices are the authored bind shape. The prefab's
        // per-bone reference pose can differ from the pose used by the skin.
        const auto& meshToModel = nodes[m_data->MeshNode];
        const auto normalToModel = meshToModel.Inverse().Transposed();
        auto geometry = std::make_shared<MeshGeometry>(m_data->Geometry);
        check(geometry->Indices.size() % 3 == 0);
        for (auto& position : geometry->Positions)
        {
            position = meshToModel.TransformPoint(position);
        }
        for (auto& normal : geometry->Normals)
        {
            const auto transformed = normalToModel.TransformDirection(normal);
            const auto length = transformed.Length();
            normal = length > 0.0f ? transformed / length : Vector3f();
        }
        if (meshToModel.Determinant() < 0.0f)
        {
            for (std::size_t index = 0; index < geometry->Indices.size(); index += 3)
            {
                std::swap(geometry->Indices[index + 1], geometry->Indices[index + 2]);
            }
        }
        m_bindPose = std::move(geometry);

        for (std::size_t vertex = 0; vertex < m_data->Influences.size(); ++vertex)
        {
            const auto& influence = m_data->Influences[vertex];
            const auto position = m_data->Geometry.Positions[vertex];
            for (std::size_t slot = 0; slot < influence.Joints.size(); ++slot)
            {
                if (influence.Weights[slot] == 0.0f)
                {
                    continue;
                }
                auto& bounds = m_jointBounds[influence.Joints[slot]];
                if (!bounds.HasVertices)
                {
                    bounds = SkinJointBounds
                    {
                        .Minimum = position,
                        .Maximum = position,
                        .HasVertices = true,
                    };
                }
                else
                {
                    for (std::size_t axis = 0; axis < 3; ++axis)
                    {
                        bounds.Minimum[axis] = std::min(bounds.Minimum[axis], position[axis]);
                        bounds.Maximum[axis] = std::max(bounds.Maximum[axis], position[axis]);
                    }
                }
            }
        }
    }

    std::u8string_view SkeletalMesh::GetName() const noexcept
    {
        return m_name;
    }

    const Skeleton& SkeletalMesh::GetSkeleton() const
    {
        return *m_skeleton;
    }

    const SkeletalMeshData& SkeletalMesh::GetData() const noexcept
    {
        return *m_data;
    }

    const std::shared_ptr<const SkeletalMeshData>& SkeletalMesh::GetSkinData() const noexcept
    {
        return m_data;
    }

    std::span<const SkinJointBounds> SkeletalMesh::GetJointBounds() const noexcept
    {
        return m_jointBounds;
    }

    const std::shared_ptr<const MeshGeometry>& SkeletalMesh::GetBindPoseGeometry() const noexcept
    {
        return m_bindPose;
    }
}
