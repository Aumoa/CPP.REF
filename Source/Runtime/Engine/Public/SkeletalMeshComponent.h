#pragma once

#include "NativeGameApi.h"
#include "AnimationClip.h"
#include "Component.h"
#include "Material.h"
#include "MeshViewVisibility.h"
#include "SkeletalMesh.h"
#include "SkeletalPose.h"
#include <array>
#include <functional>
#include "SkeletalMeshComponent.generated.h"

namespace libe
{
#if PLATFORM_WINDOWS && defined(LIBE_NATIVE_GAME_HOST)
#pragma warning(push)
#pragma warning(disable: 4251 4275)
#endif
    LIBECLASS()
    class LIBE_GAME_API SkeletalMeshComponent final : public Component
    {
        GENERATED_BODY()

    public:
        SkeletalMeshComponent() noexcept;

        LIBEFUNCTION(Property)
        SharedPtr<SkeletalMesh> GetMesh() const noexcept
        {
            return m_mesh;
        }

        LIBEFUNCTION(Property)
        void SetMesh(const SharedPtr<SkeletalMesh>& mesh);

        LIBEFUNCTION(Property)
        SharedPtr<AnimationClip> GetClip() const noexcept;
        LIBEFUNCTION(Property)
        void SetClip(const SharedPtr<AnimationClip>& clip);

        // Clip seconds per simulation second. Zero holds the clip cursor while blends keep progressing.
        LIBEFUNCTION(Property)
        float GetPlaybackRate() const noexcept;
        LIBEFUNCTION(Property)
        void SetPlaybackRate(float rate);

        // Start the target clip at time zero, fading from the current local joint pose.
        LIBEFUNCTION()
        void BlendToClip(const SharedRef<AnimationClip>& clip, float durationSeconds);
        LIBEFUNCTION(Property)
        bool IsBlending() const noexcept;

        // True after the playback cursor reaches the end of a non-looping clip.
        LIBEFUNCTION(Property)
        bool IsClipFinished() const noexcept;

        // Called on the scene owner thread after blending and before skinning, even at playback rate zero.
        // Edit only the borrowed pose inside the call. Pass an empty callback to clear the correction.
        using PosePostProcessor = std::function<void(SkeletalPose&)>;
        void SetPosePostProcessor(PosePostProcessor processor);

        LIBEFUNCTION()
        virtual void Tick(float deltaTime) override;

        std::shared_ptr<const MeshDeformationSource> GetDeformationSource() const noexcept;
        const std::shared_ptr<const MeshDeformation>& GetDeformation() const noexcept;
        std::span<const Vector3f> GetPickingPositions() const;

        LIBEFUNCTION(Property)
        SharedPtr<Material> GetMaterial() const noexcept
        {
            return m_material;
        }

        LIBEFUNCTION(Property)
        void SetMaterial(const SharedPtr<Material>& material) noexcept
        {
            m_material = material;
        }

        LIBEFUNCTION()
        void SetViewVisibility(const SharedPtr<CameraComponent>& camera, MeshViewVisibility visibility) noexcept
        {
            m_viewFilter.Set(camera, visibility);
        }

        const MeshViewFilter& GetViewFilter() const noexcept
        {
            return m_viewFilter;
        }

    private:
        void CheckPoseControls() const;
        void ResetPose() noexcept;
        std::span<const Matrix4x4f> SamplePose(const Skeleton& skeleton, const AnimationClip& clip,
            float time, float deltaTime);

        SharedPtr<SkeletalMesh> m_mesh;
        SharedPtr<Material> m_material;
        MeshViewFilter m_viewFilter;
        SharedPtr<AnimationClip> m_clip;
        std::shared_ptr<const MeshDeformationSource> m_deformationSource;
        std::shared_ptr<const MeshDeformation> m_deformation;
        std::array<std::shared_ptr<MeshDeformation>, 3> m_poseBuffers;
        PosePostProcessor m_posePostProcessor;
        std::vector<Transformf> m_blendFrom;
        std::vector<Transformf> m_blendedLocalPose;
        std::vector<Transformf> m_postProcessLocalPose;
        std::vector<Matrix4x4f> m_modelPose;
        mutable std::vector<Vector3f> m_pickingPositions;
        mutable uint64_t m_pickingRevision = 0;
        uint64_t m_poseRevision = 0;
        double m_time = 0.0;
        float m_playbackRate = 1.0f;
        float m_blendDuration = 0.0f;
        float m_blendElapsed = 0.0f;
        bool m_needsPoseRefresh = false;
        bool m_isPostProcessing = false;
    };
#if PLATFORM_WINDOWS && defined(LIBE_NATIVE_GAME_HOST)
#pragma warning(pop)
#endif
}
