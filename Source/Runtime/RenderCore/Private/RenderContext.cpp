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

    void RenderContext::InitializeOffscreen()
    {
        m_device.Initialize();
        try
        {
            m_offscreenTarget.Initialize(m_device);
        }
        catch (...)
        {
            Shutdown();
            throw;
        }
    }

    RhiOffscreenTarget& RenderContext::GetOffscreenTarget() noexcept
    {
        return m_offscreenTarget;
    }

    RhiDevice& RenderContext::GetDevice() noexcept
    {
        return m_device;
    }

    const RhiDevice& RenderContext::GetDevice() const noexcept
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
        m_offscreenTarget.Shutdown();
        m_device.Shutdown();
    }
}
