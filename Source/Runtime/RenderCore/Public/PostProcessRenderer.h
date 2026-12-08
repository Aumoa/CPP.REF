#pragma once

#include "Renderer.h"
#include "RenderSettings.h"
#include "RhiFrame.h"
#include <array>

namespace libe
{
    struct PostProcessView
    {
        RhiViewport Viewport;
        // Unique among active views in the same window. Keep the slot stable when views move.
        uint32_t ExposureSlot;
    };

    // Resolves linear HDR scene color to SDR, optionally followed by spatial SMAA 1x.
    class PostProcessRenderer final : public Renderer
    {
    public:
        void Record(RhiDevice& device, RhiFrame& frame, uint32_t width, uint32_t height,
            std::span<const PostProcessView> views, const RenderSettings& settings, float deltaTime);
        void ResetExposure() noexcept;
        virtual void Shutdown() noexcept override;

    private:
        struct ExposureResources
        {
            uint32_t SlotCount = 0;
            std::shared_ptr<RhiTexture> Meter;
            std::shared_ptr<RhiTexture> Next;
            std::shared_ptr<RhiTexture> History;
            std::shared_ptr<RhiPipeline> MeterPipeline;
            std::shared_ptr<RhiPipeline> AdaptPipeline;
            std::shared_ptr<RhiPipeline> StorePipeline;
            std::shared_ptr<RhiPipeline> ToneMapToOutput;
            std::shared_ptr<RhiPipeline> ToneMapToSdr;
        };

        void PrepareScene(RhiDevice& device, uint32_t width, uint32_t height);
        void PrepareSmaa(RhiDevice& device);
        void PrepareExposure(RhiDevice& device, std::span<const PostProcessView> views);
        void RecordExposure(std::span<RhiTexturePass, 3> passes, std::span<const PostProcessView> views,
            float manualStops, float deltaTime) const;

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
        ExposureResources m_exposure;
    };
}
