#pragma once

#include "TextBlock.h"
#include "FrameTimer.h"
#include "InputRouter.h"
#include "PlatformApplication.h"
#include "Scene.h"
#include "RenderContext.h"
#include "SimpleRenderer.h"
#include "SlateRhiRenderer.h"
#include <functional>
#include <span>
#include <chrono>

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
        RenderContext m_renderContext;
        SimpleRenderer m_simpleRenderer;
        SlateRhiRenderer m_slateRenderer;
        std::shared_ptr<class FontFace> m_uiFont;
        std::unique_ptr<TextBlock> m_fpsText;
        std::chrono::steady_clock::time_point m_fpsSampleStart;
        uint32_t m_presentedFrames = 0;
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
