#pragma once

#include "RenderView.h"
#include "Transform.h"
#include <numbers>

namespace libe
{
    enum class CameraProjection
    {
        Perspective,
        Orthographic,
    };

    // Scene-independent optics. Pose belongs to the caller, not the camera settings.
    class Camera final
    {
    public:
        CameraProjection Projection = CameraProjection::Perspective;
        float VerticalFovRadians = std::numbers::pi_v<float> / 3.0f;
        float OrthographicHeight = 10.0f;
        float NearPlane = 0.1f;
        float FarPlane = 1000.0f;

        Matrix4x4f GetProjectionMatrix(float aspectRatio) const;
        // Ignores pose.Scale. Requires a nonempty, representable pixel rectangle.
        RenderView CreateRenderView(const Transformf& pose, const RhiViewport& viewport) const;
    };

    template<class ArchiveType>
    void SerializeArchive(ArchiveType& archive, Camera& camera)
    {
        archive.Field("Projection", camera.Projection);
        archive.Field("VerticalFovRadians", camera.VerticalFovRadians);
        archive.Field("OrthographicHeight", camera.OrthographicHeight);
        archive.Field("NearPlane", camera.NearPlane);
        archive.Field("FarPlane", camera.FarPlane);
    }

}
