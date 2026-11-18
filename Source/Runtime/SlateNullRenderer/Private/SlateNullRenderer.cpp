#include "SlateNullRenderer.h"

namespace libe
{
    void SlateNullRenderer::Shutdown() noexcept
    {
        m_draws.clear();
    }

    void SlateNullRenderer::Record(RhiSwapchain*, uint32_t width, uint32_t height,
        std::span<const SlateColorRect> rectangles)
    {
        m_draws = Prepare(width, height, rectangles);
    }

    std::span<const SlatePreparedDraw> SlateNullRenderer::GetPreparedDraws() const noexcept
    {
        return m_draws;
    }
}
