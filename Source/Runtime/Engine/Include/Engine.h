#pragma once

#include <FrameTimer.h>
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
        Scene& GetScene() noexcept;
        const Scene& GetScene() const noexcept;
        void Shutdown() noexcept;

    private:
        PlatformApplication m_application;
        RhiDevice m_graphicsDevice;
        RhiSwapchain m_swapchain;
        Scene m_scene;
        ActorHandle m_triangleActor;
        ActorHandle m_cameraActor;
        ComponentHandle m_cameraComponent;
        ComponentHandle m_cameraMovement;
        FrameTimer m_frameTimer;
        bool m_waitForEvents = false;
    };
}
