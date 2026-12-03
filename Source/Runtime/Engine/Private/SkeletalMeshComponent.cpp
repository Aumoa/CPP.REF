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
        m_mesh = mesh;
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
        m_poseGeometry.reset();
    }

    std::shared_ptr<const MeshGeometry> SkeletalMeshComponent::GetRenderGeometry() const
    {
        if (!m_mesh)
        {
            return nullptr;
        }
        return m_clip && m_poseGeometry ? m_poseGeometry : m_mesh->GetBindPoseGeometry();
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
        if (time == m_time && m_poseGeometry)
        {
            return;
        }

        m_pose.resize(skeleton.GetNodes().size());
        clip->SampleModelPose(skeleton, static_cast<float>(time), m_pose);

        const auto& data = mesh->GetData();
        m_skinMatrices.resize(data.Joints.size());
        for (std::size_t index = 0; index < data.Joints.size(); ++index)
        {
            const auto& joint = data.Joints[index];
            m_skinMatrices[index] = joint.InverseBind * m_pose[joint.Node];
        }

        auto geometry = std::make_shared<MeshGeometry>(*mesh->GetBindPoseGeometry());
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
        m_poseGeometry = std::move(geometry);
        m_time = time;
    }
}
