#include "RhiDevice.h"

#include <stdexcept>

namespace libe
{
    void RhiDevice::Initialize()
    {
        const WindowSurface headless
        {
        };
        Initialize(headless);
    }

    bool RhiDevice::IsInitialized() const noexcept
    {
        return m_state != nullptr;
    }

    const RhiDeviceInfo& RhiDevice::GetInfo() const
    {
        if (!IsInitialized())
        {
            throw std::logic_error("RHI device is not initialized.");
        }

        return m_info;
    }
}
