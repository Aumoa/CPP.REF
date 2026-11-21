#include "Camera.h"

#include <cmath>
#include <limits>
#include <stdexcept>

namespace libe
{
    Matrix4x4f Camera::GetProjectionMatrix(float aspectRatio) const
    {
        if (!std::isfinite(aspectRatio) || !(aspectRatio > 0.0f))
        {
            throw std::domain_error("Camera aspect ratio must be finite and positive.");
        }

        switch (Projection)
        {
        case CameraProjection::Perspective:
            return Matrix4x4f::PerspectiveRightHanded(VerticalFovRadians, aspectRatio, NearPlane, FarPlane);
        case CameraProjection::Orthographic:
            return Matrix4x4f::OrthographicRightHanded(OrthographicHeight * aspectRatio,
                OrthographicHeight, NearPlane, FarPlane);
        default:
            throw std::domain_error("Unknown camera projection mode.");
        }
    }

    RenderView Camera::CreateRenderView(const Transformf& pose, const RhiViewport& viewport) const
    {
        if (!viewport.Fits(std::numeric_limits<uint32_t>::max(), std::numeric_limits<uint32_t>::max()))
        {
            throw std::domain_error("Render view requires a nonempty viewport within the pixel coordinate range.");
        }

        const auto view = Matrix4x4f::ViewFromPose(pose.Position, pose.Rotation);
        const auto projection = GetProjectionMatrix(static_cast<float>(viewport.Width) / static_cast<float>(viewport.Height));
        return RenderView(pose.Position, view, projection, viewport);
    }
}
