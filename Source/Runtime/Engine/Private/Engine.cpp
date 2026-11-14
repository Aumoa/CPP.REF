#include <Engine.h>

namespace libe
{
    void Engine::Initialize(const WindowDesc& desc)
    {
        m_application.OpenWindow(desc);
    }

    bool Engine::Tick()
    {
        // No renderer yet: wait for OS events instead of spinning an empty frame loop.
        // Initialize/Tick/Shutdown remain separate for future OS-driven lifecycles.
        return m_application.WaitForEvents();
    }

    void Engine::Shutdown() noexcept
    {
        m_application.CloseWindow();
    }
}
