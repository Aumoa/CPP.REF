#pragma once

#include "Renderer.h"
#include "RenderSettings.h"
#include "RhiFrame.h"
#include <array>

namespace libe
{
    // Resolves linear HDR scene color to SDR, optionally followed by spatial SMAA 1x.
    class PostProcessRenderer final : public Renderer
    {
    public:
        void Record(RhiDevice& device, RhiFrame& frame, uint32_t width, uint32_t height,
            std::span<const RhiViewport> views, const RenderSettings& settings);
        virtual void Shutdown() noexcept override;

    private:
        void PrepareScene(RhiDevice& device, uint32_t width, uint32_t height);
        void PrepareSmaa(RhiDevice& device);

        uint32_t m_width = 0;
        uint32_t m_height = 0;
        std::shared_ptr<RhiTexture> m_hdrScene;
        std::shared_ptr<RhiTexture> m_sdrScene;
        std::shared_ptr<RhiPipeline> m_toneMapToOutput;
        std::shared_ptr<RhiPipeline> m_toneMapToSdr;
        std::shared_ptr<RhiTexture> m_area;
        std::shared_ptr<RhiTexture> m_search;
        std::shared_ptr<RhiTexture> m_edges;
        std::shared_ptr<RhiTexture> m_weights;
        std::array<std::shared_ptr<RhiPipeline>, 3> m_smaaPipelines{};
    };
}
