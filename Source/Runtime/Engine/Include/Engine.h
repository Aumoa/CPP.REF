#pragma once

#include <FrameTimer.h>
#include <InputRouter.h>
#include <PlatformApplication.h>
#include <Scene.h>
#include <RhiDevice.h>
#include <RhiSwapchain.h>
#include <functional>
#include <span>
#include <vector>

namespace libe
{
    class Engine final
    {
    public:
        void Initialize(const WindowDesc& desc);
        bool Tick();
        Scene& GetScene() noexcept;
        const Scene& GetScene() const noexcept;
        // Called after the event batch is applied and before gameplay input is routed.
        using InputHandler = std::function<InputCapture(std::span<const PlatformEvent>, const InputState&)>;
        void SetInputHandler(InputHandler handler);
        const InputState& GetInputState() const noexcept;
        const RoutedInput& GetRoutedInput() const noexcept;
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
        InputState m_inputState;
        InputRouter m_inputRouter;
        RoutedInput m_routedInput;
        InputHandler m_inputHandler;
        bool m_waitForEvents = false;
    };
}
