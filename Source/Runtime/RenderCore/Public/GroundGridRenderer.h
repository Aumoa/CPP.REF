#pragma once

#include "Matrix.h"
#include "Renderer.h"
#include "RhiViewport.h"
#include <memory>

namespace libe
{
    class RhiDevice;
    class RhiPipeline;
    class RhiSwapchain;

    // Editor ground reference on the world XZ plane. The caller selects which view gets it.
    class GroundGridRenderer final : public Renderer
    {
    public:
        void Record(RhiDevice& device, RhiSwapchain& target, const RhiViewport& viewport,
            const Matrix4x4f& view, const Matrix4x4f& projection, const Vector3f& position);
        virtual void Shutdown() noexcept override;

    private:
        std::shared_ptr<RhiPipeline> m_pipeline;
    };
}
