#pragma once

#include <Matrix.h>
#include <RhiViewport.h>

namespace libe
{
    class Camera;

    // Copyable render snapshot. No camera/scene pointers and no mutable matrix caches.
    class RenderView final
    {
    public:
        const Vector3F& GetPosition() const noexcept;
        const Matrix4x4F& GetViewMatrix() const noexcept;
        const Matrix4x4F& GetProjectionMatrix() const noexcept;
        const Matrix4x4F& GetViewProjectionMatrix() const noexcept;
        const RhiViewport& GetViewport() const noexcept;
        Matrix4x4F GetLocalToClip(const Matrix4x4F& localToWorld) const noexcept;

    private:
        friend class Camera;
        RenderView(const Vector3F& position, const Matrix4x4F& view, const Matrix4x4F& projection,
            const RhiViewport& viewport);

        Vector3F m_position;
        Matrix4x4F m_view;
        Matrix4x4F m_projection;
        Matrix4x4F m_viewProjection;
        RhiViewport m_viewport;
    };
}
