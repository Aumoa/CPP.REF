#pragma once

#include "ColorBlock.h"
#include "RhiSwapchain.h"

namespace libe
{
    class SlateRenderer final
    {
    public:
        void Initialize(RhiSwapchain& target);
        void Shutdown(RhiSwapchain& target) noexcept;
        void Record(RhiSwapchain& target, uint32_t width, uint32_t height,
            std::span<const SlateColorRect> rectangles) const;

    private:
        RhiPipelineId m_pipeline;
    };
}
