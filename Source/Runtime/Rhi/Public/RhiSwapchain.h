#pragma once

#include "RhiViewport.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

namespace libe
{
    class RhiDevice;

    struct RhiVertex
    {
        std::array<float, 3> Position;
        std::array<float, 3> Color;
    };

    // Bootstrap pipeline: optional float3 position/color input and straight-alpha blending.
    struct RhiPipelineDesc
    {
        std::span<const RhiVertex> Vertices;
        std::span<const std::byte> VertexShader;
        std::span<const std::byte> PixelShader;
        bool AlphaBlend = false;
        std::string_view VertexEntryPoint = "VertexMain";
        std::string_view PixelEntryPoint = "PixelMain";
    };

    class RhiSwapchain;

    struct RhiPipelineId
    {
        const RhiSwapchain* Owner = nullptr;
        uint64_t Generation = 0;
        uint32_t Index = 0;
    };

    struct RhiDrawCommand
    {
        RhiPipelineId Pipeline;
        std::array<float, 16> Constants;
        uint32_t ConstantCount;
        uint32_t FirstVertex = 0;
        uint32_t VertexCount;
        RhiViewport Viewport;
    };

    // Main-thread frame bootstrap. Device and window outlive the swapchain.
    // Pipeline handles remain valid until explicitly destroyed or Shutdown; frame commands own their constants.
    class RhiSwapchain final
    {
    public:
        RhiSwapchain() noexcept;
        ~RhiSwapchain() noexcept;
        RhiSwapchain(const RhiSwapchain&) = delete;
        RhiSwapchain& operator=(const RhiSwapchain&) = delete;
        RhiSwapchain(RhiSwapchain&&) = delete;
        RhiSwapchain& operator=(RhiSwapchain&&) = delete;

        void Initialize(RhiDevice& device);
        RhiPipelineId CreatePipeline(const RhiPipelineDesc& desc);
        void DestroyPipeline(RhiPipelineId pipeline);
        void BeginFrame(uint32_t width, uint32_t height, const std::array<float, 4>& clearColor);
        void Draw(const RhiDrawCommand& draw);
        void Present();
        void CancelFrame() noexcept;
        void Shutdown() noexcept;

    private:
        void CreateNativePipeline(const RhiPipelineDesc& desc);
        void DestroyNativePipeline(uint32_t index);
        void PresentNative(uint32_t width, uint32_t height, const std::array<float, 4>& color,
            std::span<const RhiDrawCommand> commands);

        struct State;
        std::unique_ptr<State> m_state;
        std::vector<uint32_t> m_vertexCounts;
        std::vector<RhiDrawCommand> m_commands;
        std::array<float, 4> m_clearColor;
        uint32_t m_width = 0;
        uint32_t m_height = 0;
        bool m_recording = false;
        uint64_t m_generation = 1;
        bool m_retired = false;
    };
}
