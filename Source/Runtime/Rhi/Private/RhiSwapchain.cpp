#include "RhiSwapchain.h"

namespace libe
{
    void RhiSwapchain::Present()
    {
        EndRecording();
        try
        {
            PresentNative(m_width, m_height, m_clearColor, m_commands, m_scenePasses);
        }
        catch (...)
        {
            CancelFrame();
            throw;
        }
        CancelFrame();
    }
}
