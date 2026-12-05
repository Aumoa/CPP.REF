#pragma once

#include "RhiDevice.h"
#include "RhiOffscreenTarget.h"
#include "RhiSwapchain.h"

namespace libe
{
    // Owns the window-backed device and frame target. Renderers record independent draws.
    class RenderContext final
    {
    public:
        void Initialize(const WindowSurface& surface);
        void InitializeOffscreen();
        RhiOffscreenTarget& GetOffscreenTarget() noexcept;
        RhiDevice& GetDevice() noexcept;
        const RhiDevice& GetDevice() const noexcept;
        RhiSwapchain& GetSwapchain() noexcept;
        void Shutdown() noexcept;

    private:
        RhiDevice m_device;
        RhiSwapchain m_swapchain;
        RhiOffscreenTarget m_offscreenTarget;
    };
}
