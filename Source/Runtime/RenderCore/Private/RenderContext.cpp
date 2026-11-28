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

#if PLATFORM_WINDOWS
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
#endif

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
#if PLATFORM_WINDOWS
        m_offscreenTarget.Shutdown();
#endif
        m_device.Shutdown();
    }
}
