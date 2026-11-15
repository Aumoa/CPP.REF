#pragma once

#include <PlatformApplication.h>
#include <Scene.h>
#include <RhiDevice.h>
#include <RhiSwapchain.h>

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
        RhiSwapchain m_swapchain;
        Scene m_scene;
        ActorHandle m_triangleActor;
        bool m_waitForEvents = false;
    };
}
