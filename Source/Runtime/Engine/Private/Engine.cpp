#include <Engine.h>

namespace libe
{
    void Engine::Initialize(const WindowDesc& desc)
    {
        m_application.OpenWindow(desc);
        try
        {
            m_graphicsDevice.Initialize();
        }
        catch (...)
        {
            m_application.CloseWindow();
            throw;
        }
    }

    bool Engine::Tick()
    {
        // Device initialization only: wait for OS events until presentation is implemented.
        // Initialize/Tick/Shutdown remain separate for future OS-driven lifecycles.
        return m_application.WaitForEvents();
    }

    void Engine::Shutdown() noexcept
    {
        m_graphicsDevice.Shutdown();
        m_application.CloseWindow();
    }
}
