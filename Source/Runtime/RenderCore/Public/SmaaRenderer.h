#pragma once

#include "Renderer.h"
#include "RhiFrame.h"
#include <array>

namespace libe
{
    // Spatial SMAA 1x; owns its pipelines, lookup data and reusable frame attachments.
    class SmaaRenderer final : public Renderer
    {
    public:
        void Record(RhiDevice& device, RhiFrame& frame, uint32_t width, uint32_t height,
            std::span<const RhiViewport> views);
        virtual void Shutdown() noexcept override;

    private:
        uint32_t m_width = 0;
        uint32_t m_height = 0;
        std::shared_ptr<RhiTexture> m_area;
        std::shared_ptr<RhiTexture> m_search;
        std::shared_ptr<RhiTexture> m_scene;
        std::shared_ptr<RhiTexture> m_edges;
        std::shared_ptr<RhiTexture> m_weights;
        std::array<std::shared_ptr<RhiPipeline>, 4> m_pipelines{};
    };
}
