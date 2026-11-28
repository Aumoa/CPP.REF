#pragma once

#include "RhiFrame.h"

namespace libe
{
    // Main-thread frame target backed by a borrowed window surface.
    class RhiSwapchain final : public RhiFrame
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
        using RhiFrame::BeginFrame;
        using RhiFrame::CancelFrame;
        void Present();
        void Shutdown() noexcept;

    private:
        void PresentNative(uint32_t width, uint32_t height, const std::array<float, 4>& color,
            std::span<const RhiDrawCommand> commands, const RhiDepthMapPass& depthMap);

        struct State;
        std::unique_ptr<State> m_state;
    };
}
