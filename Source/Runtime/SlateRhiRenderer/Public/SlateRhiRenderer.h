#pragma once

#include "SlateRenderer.h"
#include <memory>

namespace libe
{
    class RhiDevice;
    class RhiPipeline;

    class SlateRhiRenderer final : public SlateRenderer
    {
    public:
        void Initialize(RhiDevice& device);
        void Shutdown() noexcept override;
        void Record(RhiSwapchain* target, uint32_t width, uint32_t height,
            std::span<const SlateColorRect> rectangles) override;

    private:
        std::shared_ptr<RhiPipeline> m_pipeline;
        std::shared_ptr<RhiPipeline> m_imagePipeline;
    };
}
