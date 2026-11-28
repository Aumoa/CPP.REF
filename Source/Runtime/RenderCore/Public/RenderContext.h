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
#if PLATFORM_WINDOWS
        void InitializeOffscreen();
        RhiOffscreenTarget& GetOffscreenTarget() noexcept;
#endif
        RhiDevice& GetDevice() noexcept;
        RhiSwapchain& GetSwapchain() noexcept;
        void Shutdown() noexcept;

    private:
        RhiDevice m_device;
        RhiSwapchain m_swapchain;
#if PLATFORM_WINDOWS
        RhiOffscreenTarget m_offscreenTarget;
#endif
    };
}
