#include <RhiDevice.h>

#include <stdexcept>

namespace libe
{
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
