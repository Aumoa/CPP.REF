#include "RenderView.h"

#include <cmath>
#include <stdexcept>

namespace libe
{
    RenderView::RenderView(const Vector3f& position, const Matrix4x4f& view, const Matrix4x4f& projection,
        const RhiViewport& viewport)
        : m_position(position)
        , m_view(view)
        , m_projection(projection)
        , m_viewProjection(view * projection)
        , m_viewport(viewport)
    {
        for (const auto& row : m_viewProjection.Rows)
        {
            for (auto value : row.Values)
            {
                if (!std::isfinite(value))
                {
                    throw std::domain_error("View/projection composition exceeds the scalar range.");
                }
            }
        }
    }

    const Vector3f& RenderView::GetPosition() const noexcept
    {
        return m_position;
    }

    const Matrix4x4f& RenderView::GetViewMatrix() const noexcept
    {
        return m_view;
    }

    const Matrix4x4f& RenderView::GetProjectionMatrix() const noexcept
    {
        return m_projection;
    }

    const Matrix4x4f& RenderView::GetViewProjectionMatrix() const noexcept
    {
        return m_viewProjection;
    }

    const RhiViewport& RenderView::GetViewport() const noexcept
    {
        return m_viewport;
    }

    ViewRay RenderView::UnprojectPixel(float x, float y) const
    {
        const float ndcX = 2.0f * (x + 0.5f) / m_viewport.Width - 1.0f;
        const float ndcY = 1.0f - 2.0f * (y + 0.5f) / m_viewport.Height;
        const auto clipToWorld = m_viewProjection.Inverse();
        const auto pointAt = [&](float depth)
        {
            const auto point = clipToWorld.TransformVector(Vector4f(ndcX, ndcY, depth, 1.0f));
            return Vector3f(point[0], point[1], point[2]) / point[3];
        };

        return ViewRay
        {
            .NearPoint = pointAt(0.0f),
            .FarPoint = pointAt(1.0f),
        };
    }

    Matrix4x4f RenderView::GetLocalToClip(const Matrix4x4f& localToWorld) const noexcept
    {
        return localToWorld * m_viewProjection;
    }
}
