#pragma once

#include "SlateRenderer.h"
#include <memory>
#include <unordered_map>

namespace libe
{
    class RhiDevice;
    class RhiPipeline;

    class SlateRhiRenderer final : public SlateRenderer
    {
    public:
        void Initialize(RhiDevice& device);
        void Shutdown() noexcept override;
        // Pending draws retain their resources; clearing only releases the cache's ownership.
        void ClearGlyphCache() noexcept;
        void Record(RhiSwapchain* target, uint32_t width, uint32_t height,
            std::span<const SlateColorRect> rectangles) override;

    private:
        std::shared_ptr<class RhiTexture> GetGlyphTexture(const std::shared_ptr<const GlyphOutline>& outline);
        RhiDevice* m_device = nullptr;
        std::unordered_map<std::shared_ptr<const GlyphOutline>, std::shared_ptr<class RhiTexture>> m_glyphs;
        std::shared_ptr<RhiPipeline> m_glyphPipeline;
        std::shared_ptr<RhiPipeline> m_pipeline;
        std::shared_ptr<RhiPipeline> m_imagePipeline;
    };
}
