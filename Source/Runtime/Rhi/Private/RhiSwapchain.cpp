#include "RhiSwapchain.h"

namespace libe
{
    void RhiSwapchain::Present()
    {
        EndRecording();
        try
        {
            PresentNative(m_width, m_height, m_clearColor, m_commands);
        }
        catch (...)
        {
            m_commands.clear();
            throw;
        }
        m_commands.clear();
    }
}
