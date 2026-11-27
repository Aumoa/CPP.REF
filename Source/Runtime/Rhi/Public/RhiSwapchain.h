#pragma once

#include "RhiViewport.h"
#include "RhiPipeline.h"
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

    struct RhiDrawCommand
    {
        std::shared_ptr<RhiPipeline> Pipeline;
        std::array<float, 16> Constants;
        uint32_t ConstantCount;
        uint32_t FirstVertex = 0;
        uint32_t VertexCount;
        RhiViewport Viewport;
        std::shared_ptr<class RhiTexture> Texture = nullptr;
    };

    // Main-thread frame bootstrap. Device and window outlive the swapchain.
    // Recorded commands retain pipelines; device and window outlive the swapchain.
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
        // RGB inputs/shader outputs are linear light; the Windows/Linux/macOS target encodes sRGB.
        // Alpha is linear coverage/opacity and is never sRGB transformed.
        // BeginFrame requires an initialized swapchain, nonzero dimensions and no active frame.
        void BeginFrame(uint32_t width, uint32_t height, const std::array<float, 4>& clearColor);
        // Draw requires an active frame. This precondition is diagnosed when DO_CHECK is enabled.
        void Draw(const RhiDrawCommand& draw);
        void Present();
        void CancelFrame() noexcept;
        void Shutdown() noexcept;

    private:
        void PresentNative(uint32_t width, uint32_t height, const std::array<float, 4>& color,
            std::span<const RhiDrawCommand> commands);

        struct State;
        std::unique_ptr<State> m_state;
        const void* m_deviceIdentity = nullptr;
        std::vector<RhiDrawCommand> m_commands;
        std::array<float, 4> m_clearColor;
        uint32_t m_width = 0;
        uint32_t m_height = 0;
        bool m_recording = false;
    };
}
