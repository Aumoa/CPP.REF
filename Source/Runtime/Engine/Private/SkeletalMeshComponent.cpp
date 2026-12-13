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

        Transformf BlendTransform(const Transformf& from, const Transformf& to, float weight)
        {
            const auto a = from.Rotation.Normalized();
            const auto b = to.Rotation.Normalized();
            const float dot = Vector3f::Dot(a.Vector_, b.Vector_) + a.W * b.W;
            const float targetWeight = dot < 0.0f ? -weight : weight;
            // Pose-to-matrix conversion normalizes the blended rotation.
            const auto rotation = Quaternionf(a.Vector_ * (1.0f - weight) + b.Vector_ * targetWeight,
                a.W * (1.0f - weight) + b.W * targetWeight);
            return Transformf
            {
                .Position = from.Position + (to.Position - from.Position) * weight,
                .Rotation = rotation,
                .Scale = from.Scale + (to.Scale - from.Scale) * weight,
            };
        }
    }

    SkeletalMeshComponent::SkeletalMeshComponent() noexcept
    {
        SetTickEnabled(true);
    }

    void SkeletalMeshComponent::SetMesh(const SharedPtr<SkeletalMesh>& mesh)
    {
        CheckPoseControls();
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
        CheckPoseControls();
        CheckCompatibility(m_mesh, clip);
        m_clip = clip;
        ResetPose();
    }

    float SkeletalMeshComponent::GetPlaybackRate() const noexcept
    {
        return m_playbackRate;
    }

    void SkeletalMeshComponent::SetPlaybackRate(float rate)
    {
        CheckPoseControls();
        if (!std::isfinite(rate) || rate < 0.0f)
        {
            throw std::invalid_argument("Animation playback rate must be finite and nonnegative.");
        }

        m_playbackRate = rate;
    }

    void SkeletalMeshComponent::BlendToClip(const SharedRef<AnimationClip>& clip, float durationSeconds)
    {
        CheckPoseControls();
        if (!std::isfinite(durationSeconds) || durationSeconds < 0.0f)
        {
            throw std::invalid_argument("Animation blend duration must be finite and nonnegative.");
        }
        if (durationSeconds == 0.0f || !m_mesh || !m_clip)
        {
            SetClip(clip);
            return;
        }

        CheckCompatibility(m_mesh, clip);
        if (!IsBlending())
        {
            const auto currentPose = m_clip->SampleLocalPose(m_mesh->GetSkeleton(), static_cast<float>(m_time));
            m_blendFrom.assign(currentPose.begin(), currentPose.end());
        }
        else if (m_blendElapsed > 0.0f)
        {
            m_blendFrom = m_blendedLocalPose;
        }
        m_clip = clip;
        m_time = 0.0;
        m_blendDuration = durationSeconds;
        m_blendElapsed = 0.0f;
    }

    bool SkeletalMeshComponent::IsBlending() const noexcept
    {
        return m_blendDuration > 0.0f;
    }

    bool SkeletalMeshComponent::IsClipFinished() const noexcept
    {
        return m_clip && !m_clip->IsLooping() && m_time >= m_clip->GetDuration();
    }

    void SkeletalMeshComponent::SetPosePostProcessor(PosePostProcessor processor)
    {
        CheckPoseControls();
        m_needsPoseRefresh |= static_cast<bool>(m_posePostProcessor);
        m_posePostProcessor = std::move(processor);
    }

    void SkeletalMeshComponent::CheckPoseControls() const
    {
        if (m_isPostProcessing)
        {
            throw std::logic_error("Cannot change animation controls or tick a mesh during its pose post-processing.");
        }
    }

    void SkeletalMeshComponent::ResetPose() noexcept
    {
        m_time = 0.0;
        m_blendDuration = 0.0f;
        m_blendElapsed = 0.0f;
        m_deformation.reset();
    }

    std::span<const Matrix4x4f> SkeletalMeshComponent::SamplePose(const Skeleton& skeleton, const AnimationClip& clip,
        float time, float deltaTime)
    {
        if (IsBlending())
        {
            m_blendElapsed += deltaTime;
            if (m_blendElapsed >= m_blendDuration)
            {
                m_blendDuration = 0.0f;
            }
        }

        if (!IsBlending() && !m_posePostProcessor)
        {
            return clip.SampleModelPose(skeleton, time);
        }

        auto localPose = clip.SampleLocalPose(skeleton, time);
        if (IsBlending())
        {
            const float fraction = m_blendElapsed / m_blendDuration;
            const float weight = fraction * fraction * (3.0f - 2.0f * fraction);
            m_blendedLocalPose.resize(localPose.size());
            for (std::size_t index = 0; index < localPose.size(); ++index)
            {
                m_blendedLocalPose[index] = BlendTransform(m_blendFrom[index], localPose[index], weight);
            }
            localPose = m_blendedLocalPose;
        }

        m_modelPose.resize(localPose.size());
        skeleton.BuildModelPose(localPose, m_modelPose);
        if (m_posePostProcessor)
        {
            m_postProcessLocalPose.assign(localPose.begin(), localPose.end());
            SkeletalPose pose(skeleton, m_postProcessLocalPose, m_modelPose);
            struct PostProcessScope
            {
                bool& IsActive;

                ~PostProcessScope()
                {
                    IsActive = false;
                }
            } scope{m_isPostProcessing};
            m_isPostProcessing = true;
            m_posePostProcessor(pose);
        }
        return m_modelPose;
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
        CheckPoseControls();
        if (!m_mesh || !m_clip)
        {
            return;
        }

        const auto mesh = m_mesh.Borrow();
        const auto clip = m_clip.Borrow();
        const auto& skeleton = mesh->GetSkeleton();
        const double duration = clip->GetDuration();
        const double elapsed = m_time + static_cast<double>(deltaTime) * m_playbackRate;
        const double time = clip->IsLooping() ? std::fmod(elapsed, duration) : std::min(elapsed, duration);
        if (!IsBlending() && !m_posePostProcessor && !m_needsPoseRefresh && time == m_time && m_deformation)
        {
            return;
        }

        const auto pose = SamplePose(skeleton, *clip, static_cast<float>(time), deltaTime);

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
        m_needsPoseRefresh = false;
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
