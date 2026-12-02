#pragma once

#include "RenderView.h"
#include "Transform.h"
#include <numbers>
#include "Camera.generated.h"

namespace libe
{
    LIBEENUM()
    enum class CameraProjection : int32_t
    {
        Perspective = 0,
        Orthographic = 1,
    };

    // Scene-independent optics. Pose belongs to the caller, not the camera settings.
    LIBESTRUCT()
    struct Camera final
    {
        GENERATED_BODY()

    public:
        LIBEPROPERTY()
        CameraProjection Projection = CameraProjection::Perspective;
        LIBEPROPERTY()
        float VerticalFovRadians = std::numbers::pi_v<float> / 3.0f;
        LIBEPROPERTY()
        float OrthographicHeight = 10.0f;
        LIBEPROPERTY()
        float NearPlane = 0.1f;
        LIBEPROPERTY()
        float FarPlane = 1000.0f;

        Matrix4x4f GetProjectionMatrix(float aspectRatio) const;
        // Ignores pose.Scale. Requires a nonempty, representable pixel rectangle.
        RenderView CreateRenderView(const Transformf& pose, const RhiViewport& viewport) const;
    };

}
