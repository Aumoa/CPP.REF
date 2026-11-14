#pragma once

#include <PlatformApplication.h>
#include <RhiDevice.h>

namespace libe
{
    class Engine final
    {
    public:
        void Initialize(const WindowDesc& desc);
        bool Tick();
        void Shutdown() noexcept;

    private:
        PlatformApplication m_application;
        RhiDevice m_graphicsDevice;
    };
}
