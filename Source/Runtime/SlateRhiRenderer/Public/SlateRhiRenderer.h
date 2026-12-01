#pragma once

#include "SlateRenderer.h"
#include <cstddef>
#include <memory>
#include <unordered_map>
#include <vector>

namespace libe
{
    class RhiDevice;
    class RhiPipeline;

    class SlateRhiRenderer final : public SlateRenderer
    {
    public:
        void Initialize(RhiDevice& device);
        virtual void Shutdown() noexcept override;
        // Pending draws retain their resources; clearing only releases the cache's ownership.
        void ClearGlyphCache() noexcept;
        virtual void Record(RhiFrame* target, uint32_t width, uint32_t height,
            std::span<const SlateColorRect> rectangles) override;

    private:
        struct GlyphData
        {
            std::shared_ptr<class RhiTexture> Texture;
            uint32_t Offset;
        };
        struct GlyphPage
        {
            std::shared_ptr<class RhiTexture> Texture;
            uint32_t Height;
            uint32_t UsedRows;
        };
        const GlyphData& GetGlyphData(const std::shared_ptr<const GlyphOutline>& outline);
        struct CoveragePage
        {
            std::shared_ptr<class RhiTexture> Texture;
            uint32_t Width;
            uint32_t Height;
        };
        std::vector<CoveragePage> m_coveragePages;
        std::vector<std::byte> m_frameScratch;
        std::shared_ptr<RhiPipeline> m_coveragePipeline;
        std::shared_ptr<RhiPipeline> m_coverageImagePipeline;
        RhiDevice* m_device = nullptr;
        std::unordered_map<std::shared_ptr<const GlyphOutline>, GlyphData> m_glyphs;
        std::vector<GlyphPage> m_glyphPages;
        std::shared_ptr<RhiPipeline> m_glyphPipeline;
        std::shared_ptr<RhiPipeline> m_pipeline;
        std::shared_ptr<RhiPipeline> m_imagePipeline;
    };
}
