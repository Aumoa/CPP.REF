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

    class SkyRenderer final : public Renderer
    {
    public:
        void Initialize(RhiDevice& device);
        virtual void Shutdown() noexcept override;
        void Record(RhiSwapchain& target, const RhiViewport& viewport, const Matrix4x4f& view,
            const Matrix4x4f& projection) const;

    private:
        std::shared_ptr<RhiPipeline> m_pipeline;
    };
}
