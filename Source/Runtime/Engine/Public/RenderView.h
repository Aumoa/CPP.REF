#pragma once

#include "Matrix.h"
#include "RhiViewport.h"

namespace libe
{
    struct Camera;
    class CameraComponent;

    struct ViewRay
    {
        Vector3f NearPoint;
        Vector3f FarPoint;
    };

    // Copyable render snapshot. No camera/scene pointers and no mutable matrix caches.
    class RenderView final
    {
    public:
        const Vector3f& GetPosition() const noexcept;
        const Matrix4x4f& GetViewMatrix() const noexcept;
        const Matrix4x4f& GetProjectionMatrix() const noexcept;
        const Matrix4x4f& GetViewProjectionMatrix() const noexcept;
        const RhiViewport& GetViewport() const noexcept;
        // Coordinates are measured from the top-left pixel of this view.
        ViewRay UnprojectPixel(float x, float y) const;
        Matrix4x4f GetLocalToClip(const Matrix4x4f& localToWorld) const noexcept;

    private:
        friend struct Camera;
        friend class CameraComponent;
        RenderView(const Vector3f& position, const Matrix4x4f& view, const Matrix4x4f& projection,
            const RhiViewport& viewport);

        Vector3f m_position;
        Matrix4x4f m_view;
        Matrix4x4f m_projection;
        Matrix4x4f m_viewProjection;
        RhiViewport m_viewport;
        uint64_t m_cameraId = 0;
    };
}
