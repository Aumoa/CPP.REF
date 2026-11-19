#pragma once

#include "SlateRenderer.h"

namespace libe
{
    class SlateNullRenderer final : public SlateRenderer
    {
    public:
        void Shutdown() noexcept override;
        void Record(RhiSwapchain* target, uint32_t width, uint32_t height,
            std::span<const SlateColorRect> rectangles) override;
        // The returned view is invalidated by Record, Shutdown, or destruction.
        std::span<const SlatePreparedDraw> GetPreparedDraws() const noexcept;

    private:
        std::vector<SlatePreparedDraw> m_draws;
    };
}
