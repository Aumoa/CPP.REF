#pragma once

#include "Launch.h"
#include "MobileFrameState.h"
#include "RhiDevice.h"
#include "RhiSwapchain.h"
#include <stdexcept>

namespace libe
{
    class MobileGraphics
    {
    public:
        // Returns true on the first frame of a drawable size.
        bool Draw(const ApplicationDesc& application, const WindowSurface& surface, MobileFrameState& frames)
        {
            if (!m_render)
            {
                if (!application.CreateRenderer)
                {
                    throw std::invalid_argument("A mobile application must supply CreateRenderer.");
                }

                m_device.Initialize(surface);
                m_swapchain.Initialize(m_device);
                m_render = application.CreateRenderer(m_device);
                if (!m_render)
                {
                    throw std::logic_error("CreateRenderer returned an empty callback.");
                }
            }

            m_render(m_swapchain, surface, frames.BeginFrame());
            frames.EndFrame();
            const bool resized = m_width != surface.Width || m_height != surface.Height;
            m_width = surface.Width;
            m_height = surface.Height;
            return resized;
        }

        const RhiDeviceInfo& GetInfo() const
        {
            return m_device.GetInfo();
        }

        void Shutdown() noexcept
        {
            m_render = nullptr;
            m_swapchain.Shutdown();
            m_device.Shutdown();
            m_width = 0;
            m_height = 0;
        }

    private:
        RhiDevice m_device;
        RhiSwapchain m_swapchain;
        RenderFrame m_render;
        uint32_t m_width = 0;
        uint32_t m_height = 0;
    };
}
