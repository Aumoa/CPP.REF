#include "SkeletalMeshComponent.h"
#include <algorithm>
#include <cmath>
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
        auto source = mesh ? std::make_shared<const MeshDeformationSource>(mesh->GetBindPoseGeometry()) : nullptr;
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
        m_skinMatrices.resize(data.Joints.size());
        for (std::size_t index = 0; index < data.Joints.size(); ++index)
        {
            const auto& joint = data.Joints[index];
            m_skinMatrices[index] = joint.InverseBind * pose[joint.Node];
        }

        // Recycle only slots whose previous results are no longer visible to render frames.
        const auto poseSlot = std::ranges::find_if(m_poseBuffers, [](const auto& buffer)
        {
            return buffer.use_count() <= 1;
        });
        auto geometry = poseSlot != m_poseBuffers.end() && *poseSlot ? *poseSlot : std::make_shared<MeshDeformation>();
        if (poseSlot != m_poseBuffers.end() && !*poseSlot)
        {
            *poseSlot = geometry;
        }
        geometry->Positions.resize(data.Geometry.Positions.size());
        geometry->Normals.resize(data.Geometry.Normals.size());
        for (std::size_t vertex = 0; vertex < geometry->Positions.size(); ++vertex)
        {
            const auto& influence = data.Influences[vertex];
            Matrix4x4f skin;
            for (std::size_t slot = 0; slot < influence.Joints.size(); ++slot)
            {
                const float weight = influence.Weights[slot];
                if (weight == 0.0f)
                {
                    continue;
                }
                const auto& matrix = m_skinMatrices[influence.Joints[slot]];
                for (std::size_t row = 0; row < 4; ++row)
                {
                    skin[row] += matrix[row] * weight;
                }
            }

            geometry->Positions[vertex] = skin.TransformPoint(data.Geometry.Positions[vertex]);

            // Cofactors transform normals under non-uniform scale without dividing by the determinant.
            const auto x = Vector3f(skin[0][0], skin[0][1], skin[0][2]);
            const auto y = Vector3f(skin[1][0], skin[1][1], skin[1][2]);
            const auto z = Vector3f(skin[2][0], skin[2][1], skin[2][2]);
            const auto cofactorX = Vector3f::Cross(y, z);
            const auto& source = data.Geometry.Normals[vertex];
            const auto normal = cofactorX * source[0] + Vector3f::Cross(z, x) * source[1] +
                Vector3f::Cross(x, y) * source[2];
            const float length = normal.Length();
            geometry->Normals[vertex] = length > 0.0f && std::isfinite(length)
                ? normal * ((Vector3f::Dot(x, cofactorX) < 0.0f ? -1.0f : 1.0f) / length)
                : Vector3f();
        }

        // View capture retains this immutable result while the render thread is using it.
        geometry->Revision = ++m_poseRevision;
        m_deformation = std::move(geometry);
        m_time = time;
    }
}
