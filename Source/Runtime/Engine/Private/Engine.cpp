#include <Engine.h>

namespace libe
{
    void Engine::Initialize(const WindowDesc& desc)
    {
        m_application.OpenWindow(desc);
        try
        {
            m_graphicsDevice.Initialize(m_application.GetWindowSurface());
            m_swapchain.Initialize(m_graphicsDevice);
            m_waitForEvents = false;
        }
        catch (...)
        {
            m_swapchain.Shutdown();
            m_graphicsDevice.Shutdown();
            m_application.CloseWindow();
            throw;
        }
    }

    bool Engine::Tick()
    {
        // A static editor redraws only on window events, including exposure and restore.
        if (!(m_waitForEvents ? m_application.WaitForEvents() : m_application.PollEvents()))
        {
            return false;
        }

        m_waitForEvents = true;
        const auto surface = m_application.GetWindowSurface();

        // A size-dependent diagnostic color distinguishes fresh output from compositor scaling.
        const std::array<float, 4> color
        {
            0.0f, surface.m_width < 1000 ? 1.0f : 0.0f, 1.0f, 1.0f,
        };
        m_swapchain.ClearAndPresent(surface.m_width, surface.m_height, color);
        return true;
    }

    void Engine::Shutdown() noexcept
    {
        m_swapchain.Shutdown();
        m_graphicsDevice.Shutdown();
        m_application.CloseWindow();
    }
}
