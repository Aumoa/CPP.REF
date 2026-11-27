#pragma once

#include "TextBlock.h"
#include "EngineOverlay.h"
#include "FrameTimer.h"
#include "InputRouter.h"
#include "PlatformApplication.h"
#include "Scene.h"
#include "WeakPtr.h"
#include "RenderContext.h"
#include "SimpleRenderer.h"
#include "SlateRhiRenderer.h"
#include <functional>
#include <span>
#include <chrono>

namespace libe
{
    class CameraComponent;
    class DebugCameraMovementComponent;

    class Engine final
    {
    public:
        ~Engine() noexcept;
        void Initialize(const WindowDesc& desc);
        bool Tick();
        SharedPtr<Scene> GetScene() noexcept;
        SharedPtr<const Scene> GetScene() const noexcept;
        const std::shared_ptr<class FontFace>& GetUiFont() const noexcept;
        void SetOverlay(std::unique_ptr<EngineOverlay> overlay) noexcept;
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
        SharedPtr<TextBlock> m_fpsText;
        std::unique_ptr<EngineOverlay> m_overlay;
        std::chrono::steady_clock::time_point m_fpsSampleStart;
        uint32_t m_presentedFrames = 0;
        SharedPtr<Scene> m_scene = MakeShared<Scene>();
        WeakPtr<Actor> m_triangleActor;
        WeakPtr<CameraComponent> m_cameraComponent;
        WeakPtr<DebugCameraMovementComponent> m_cameraMovement;
        FrameTimer m_frameTimer;
        InputState m_inputState;
        InputRouter m_inputRouter;
        RoutedInput m_routedInput;
        InputHandler m_inputHandler;
        bool m_waitForEvents = false;
    };
}
