#pragma once

#include "ColorBlock.h"
#include "RhiSwapchain.h"

namespace libe
{
    class SlateRenderer final
    {
    public:
        void Initialize(RhiDevice& device);
        void Shutdown() noexcept;
        void Record(RhiSwapchain& target, uint32_t width, uint32_t height,
            std::span<const SlateColorRect> rectangles) const;

    private:
        std::shared_ptr<RhiPipeline> m_pipeline;
    };
}
