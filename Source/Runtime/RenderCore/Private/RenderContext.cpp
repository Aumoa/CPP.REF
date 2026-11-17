#include "RenderContext.h"

namespace libe
{
    void RenderContext::Initialize(const WindowSurface& surface)
    {
        m_device.Initialize(surface);
        try
        {
            m_swapchain.Initialize(m_device);
        }
        catch (...)
        {
            Shutdown();
            throw;
        }
    }

    RhiDevice& RenderContext::GetDevice() noexcept
    {
        return m_device;
    }

    RhiSwapchain& RenderContext::GetSwapchain() noexcept
    {
        return m_swapchain;
    }

    void RenderContext::Shutdown() noexcept
    {
        m_swapchain.Shutdown();
        m_device.Shutdown();
    }
}
