#include "RhiSwapchain.h"

namespace libe
{
    void RhiSwapchain::Present()
    {
        EndRecording();
        try
        {
            PresentNative(m_width, m_height, m_clearColor, m_framePasses.SceneColor, m_framePasses);
        }
        catch (...)
        {
            CancelFrame();
            throw;
        }
        CancelFrame();
    }
}
