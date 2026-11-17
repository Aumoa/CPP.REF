#pragma once

#include "RhiDevice.h"
#include "RhiSwapchain.h"

namespace libe
{
    // Owns the window-backed device and frame target. Renderers record independent draws.
    class RenderContext final
    {
    public:
        void Initialize(const WindowSurface& surface);
        RhiDevice& GetDevice() noexcept;
        RhiSwapchain& GetSwapchain() noexcept;
        void Shutdown() noexcept;

    private:
        RhiDevice m_device;
        RhiSwapchain m_swapchain;
    };
}
