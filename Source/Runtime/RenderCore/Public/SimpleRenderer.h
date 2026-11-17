#pragma once

#include "Matrix.h"
#include "RhiSwapchain.h"

namespace libe
{
    struct RenderTriangle
    {
        Matrix4x4F LocalToWorld;
        Matrix4x4F ViewProjection;
        RhiViewport Viewport;
    };

    class SimpleRenderer final
    {
    public:
        void Initialize(RhiSwapchain& target, std::span<const RhiVertex> vertices);
        void Shutdown(RhiSwapchain& target) noexcept;
        void Record(RhiSwapchain& target, const RenderTriangle& triangle) const;

    private:
        RhiPipelineId m_pipeline;
    };
}
