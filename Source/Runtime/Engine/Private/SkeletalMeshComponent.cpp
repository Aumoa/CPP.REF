#include "SkeletalMeshComponent.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace libe
{
    namespace
    {
        void CheckCompatibility(const SharedPtr<SkeletalMesh>& mesh, const SharedPtr<AnimationClip>& clip)
        {
            if (mesh && clip && mesh->GetSkeleton().GetGuid() != clip->GetSkeletonGuid())
            {
                throw std::invalid_argument("The animation clip and skeletal mesh must use the same skeleton.");
            }
        }
    }

    SkeletalMeshComponent::SkeletalMeshComponent() noexcept
    {
        SetTickEnabled(true);
    }

    void SkeletalMeshComponent::SetMesh(const SharedPtr<SkeletalMesh>& mesh)
    {
        CheckCompatibility(mesh, m_clip);
        auto source = mesh ? std::make_shared<const MeshDeformationSource>(mesh->GetBindPoseGeometry(), mesh->GetSkinData()) : nullptr;
        m_mesh = mesh;
        m_deformationSource = std::move(source);
        ResetPose();
    }

    SharedPtr<AnimationClip> SkeletalMeshComponent::GetClip() const noexcept
    {
        return m_clip;
    }

    void SkeletalMeshComponent::SetClip(const SharedPtr<AnimationClip>& clip)
    {
        CheckCompatibility(m_mesh, clip);
        m_clip = clip;
        ResetPose();
    }

    bool SkeletalMeshComponent::IsClipFinished() const noexcept
    {
        return m_clip && !m_clip->IsLooping() && m_time >= m_clip->GetDuration();
    }

    void SkeletalMeshComponent::ResetPose() noexcept
    {
        m_time = 0.0;
        m_deformation.reset();
    }

    std::shared_ptr<const MeshDeformationSource> SkeletalMeshComponent::GetDeformationSource() const noexcept
    {
        return m_mesh ? m_deformationSource : nullptr;
    }

    const std::shared_ptr<const MeshDeformation>& SkeletalMeshComponent::GetDeformation() const noexcept
    {
        return m_deformation;
    }

    void SkeletalMeshComponent::Tick(float deltaTime)
    {
        if (!m_mesh || !m_clip)
        {
            return;
        }

        const auto mesh = m_mesh.Borrow();
        const auto clip = m_clip.Borrow();
        const auto& skeleton = mesh->GetSkeleton();
        const double duration = clip->GetDuration();
        const double elapsed = m_time + deltaTime;
        const double time = clip->IsLooping() ? std::fmod(elapsed, duration) : std::min(elapsed, duration);
        if (time == m_time && m_deformation)
        {
            return;
        }

        const auto pose = clip->SampleModelPose(skeleton, static_cast<float>(time));

        const auto& data = mesh->GetData();
        const auto jointBounds = mesh->GetJointBounds();
        const auto poseSlot = std::ranges::find_if(m_poseBuffers, [](const auto& buffer)
        {
            return buffer.use_count() <= 1;
        });
        auto deformation = poseSlot != m_poseBuffers.end() && *poseSlot ? *poseSlot : std::make_shared<MeshDeformation>();
        if (poseSlot != m_poseBuffers.end() && !*poseSlot)
        {
            *poseSlot = deformation;
        }

        // A blended vertex lies inside the union of its transformed joint bounds.
        auto& palette = deformation->Palette;
        palette.resize(data.Joints.size());
        Vector3f minimum(std::numeric_limits<float>::infinity());
        Vector3f maximum(-std::numeric_limits<float>::infinity());
        for (std::size_t index = 0; index < data.Joints.size(); ++index)
        {
            const auto& joint = data.Joints[index];
            const auto& matrix = palette[index] = joint.InverseBind * pose[joint.Node];
            const auto& bounds = jointBounds[index];
            if (!bounds.HasVertices)
            {
                continue;
            }

            const auto half = (bounds.Maximum - bounds.Minimum) * 0.5f;
            const auto center = matrix.TransformPoint(bounds.Minimum + half);
            for (std::size_t axis = 0; axis < 3; ++axis)
            {
                const float extent = std::abs(matrix[0][axis]) * half[0] + std::abs(matrix[1][axis]) * half[1] +
                    std::abs(matrix[2][axis]) * half[2];
                minimum[axis] = std::min(minimum[axis], center[axis] - extent);
                maximum[axis] = std::max(maximum[axis], center[axis] + extent);
            }
        }
        for (std::size_t axis = 0; axis < 3; ++axis)
        {
            // Account for the import format's tolerance on normalized weights.
            const float margin = std::max(1.0f, std::max(std::abs(minimum[axis]), std::abs(maximum[axis]))) * 0.0002f;
            minimum[axis] -= margin;
            maximum[axis] += margin;
        }
        deformation->Minimum = minimum;
        deformation->Maximum = maximum;
        deformation->Revision = ++m_poseRevision;
        m_deformation = std::move(deformation);
        m_time = time;
    }

    std::span<const Vector3f> SkeletalMeshComponent::GetPickingPositions() const
    {
        if (!m_deformation)
        {
            return m_deformationSource->BindGeometry->Positions;
        }
        if (m_deformation->Revision != m_pickingRevision)
        {
            const auto& skinData = *m_deformationSource->Skin;
            m_pickingPositions.resize(skinData.Geometry.Positions.size());
            for (std::size_t index = 0; index < m_pickingPositions.size(); ++index)
            {
                const auto& influence = skinData.Influences[index];
                Matrix4x4f skin;
                for (std::size_t slot = 0; slot < influence.Joints.size(); ++slot)
                {
                    const float weight = influence.Weights[slot];
                    if (weight == 0.0f)
                    {
                        continue;
                    }

                    const auto& matrix = m_deformation->Palette[influence.Joints[slot]];
                    for (std::size_t row = 0; row < 4; ++row)
                    {
                        skin[row] += matrix[row] * weight;
                    }
                }
                m_pickingPositions[index] = skin.TransformPoint(skinData.Geometry.Positions[index]);
            }
            m_pickingRevision = m_deformation->Revision;
        }
        return m_pickingPositions;
    }
}
