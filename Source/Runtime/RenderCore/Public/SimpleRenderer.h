#pragma once

#include "Matrix.h"
#include "Renderer.h"
#include "RhiSwapchain.h"

namespace libe
{
    struct RenderTriangle
    {
        Matrix4x4F LocalToWorld;
        Matrix4x4F ViewProjection;
        RhiViewport Viewport;
    };

    class SimpleRenderer final : public Renderer
    {
    public:
        void Initialize(RhiDevice& device, std::span<const RhiVertex> vertices);
        void Shutdown() noexcept override;
        void Record(RhiSwapchain& target, const RenderTriangle& triangle) const;

    private:
        std::shared_ptr<RhiPipeline> m_pipeline;
    };
}
