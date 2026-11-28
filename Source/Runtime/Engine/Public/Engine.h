#pragma once

#include "EngineOverlay.h"
#include "FrameTimer.h"
#include "GroundGridRenderer.h"
#include "InputRouter.h"
#include "PlatformApplication.h"
#include "Scene.h"
#include "RenderContext.h"
#include "SkyRenderer.h"
#include "SlateRhiRenderer.h"
#include "StaticMeshRenderer.h"
#include <functional>
#include <memory>
#include <span>

namespace libe
{
    class Engine final
    {
    public:
        ~Engine() noexcept;
        void Initialize(const WindowDesc& desc);
        bool Tick();
#if PLATFORM_WINDOWS
        void InitializeOffscreen();
        // Advances the scene and overlay once and reads back a tightly packed sRGB RGBA8 frame.
        std::vector<uint8_t> TickOffscreen(uint32_t width, uint32_t height, float deltaTime,
            std::span<const PlatformEvent> events = std::span<const PlatformEvent>());
#endif
        SharedPtr<Scene> GetScene() noexcept;
        SharedPtr<const Scene> GetScene() const noexcept;
        void SetOverlay(std::unique_ptr<EngineOverlay> overlay) noexcept;
        // Called after the event batch is applied and before gameplay input is routed.
        using InputHandler = std::function<InputCapture(std::span<const PlatformEvent>, const InputState&)>;
        void SetInputHandler(InputHandler handler);
        const InputState& GetInputState() const noexcept;
        const RoutedInput& GetRoutedInput() const noexcept;
        void Shutdown() noexcept;

    private:
        void InitializeRenderers();
        bool ApplyFrameInput(uint32_t width, uint32_t height, std::span<const PlatformEvent> events, bool windowed);
        void RecordFrame(RhiFrame& target, uint32_t width, uint32_t height, float deltaTime);

        PlatformApplication m_application;
        RenderContext m_renderContext;
        SkyRenderer m_skyRenderer;
        GroundGridRenderer m_groundGridRenderer;
        StaticMeshRenderer m_staticMeshRenderer;
        SlateRhiRenderer m_slateRenderer;
        std::unique_ptr<EngineOverlay> m_overlay;
        SharedPtr<Scene> m_scene = MakeShared<Scene>();
        FrameTimer m_frameTimer;
        InputState m_inputState;
        InputRouter m_inputRouter;
        RoutedInput m_routedInput;
        InputHandler m_inputHandler;
        bool m_waitForEvents = false;
    };
}
