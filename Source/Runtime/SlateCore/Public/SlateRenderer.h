#pragma once

#include "Renderer.h"
#include "SlateDrawData.h"
#include <span>
#include <vector>

namespace libe
{
    class RhiSwapchain;

    class SlateRenderer : public Renderer
    {
    public:
        // A GPU renderer requires a target; a headless renderer may accept nullptr.
        virtual void Record(RhiSwapchain* target, uint32_t width, uint32_t height,
            std::span<const SlateColorRect> rectangles) = 0;

    protected:
        static std::vector<SlatePreparedDraw> Prepare(uint32_t width, uint32_t height,
            std::span<const SlateColorRect> rectangles);
    };
}
