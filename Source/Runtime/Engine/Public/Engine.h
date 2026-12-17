#pragma once

#include "BuildConfig.h"
#include "PlatformDefines.h"
#include "Scene.h"
#include "WeakPtr.h"

#if !LIBE_SERVER
#include "EngineOverlay.h"
#include "FrameTimer.h"
#include "InputRouter.h"
#include "PlatformApplication.h"
#include "WindowRenderer.h"
#include <functional>
#include <memory>
#include <optional>
#include <span>
#endif

namespace libe
{
    class RenderThread;
    class CameraComponent;

#if !LIBE_SERVER
    enum class OffscreenRenderPolicy
    {
        Always,
        OnDemand,
    };
#endif

    class Engine final
    {
    public:
        Engine();
        ~Engine() noexcept;
#if LIBE_SERVER
        void Tick(float deltaTime);
        void RequestExit() noexcept;
        bool IsExitRequested() const noexcept;
#else
#if !PLATFORM_ANDROID && !PLATFORM_IOS
        void Initialize(const WindowDesc& desc);
        bool Tick();
#endif
        void InitializeOffscreen();
        // Advances the scene and overlay once and reads back a tightly packed sRGB RGBA8 frame.
        // OnDemand returns an empty vector when the previous image is still current.
        std::vector<uint8_t> TickOffscreen(uint32_t width, uint32_t height, float deltaTime,
            std::span<const PlatformEvent> events = std::span<const PlatformEvent>(), float dpiScale = 1,
            OffscreenRenderPolicy policy = OffscreenRenderPolicy::Always);
#endif
        // Returns the live simulation scene when it is set, otherwise the engine-owned edit/default scene.
        SharedPtr<Scene> GetScene() noexcept;
        SharedPtr<const Scene> GetScene() const noexcept;
        // Installs an already loaded scene on the owner thread and invalidates the old scene.
        void ReplaceScene(const SharedRef<Scene>& scene);
        // The caller keeps ownership of an override scene. Empty suspends gameplay and presents the default scene.
        void SetSimulationScene(const SharedPtr<Scene>& scene);
        void Shutdown() noexcept;

#if !LIBE_SERVER
        const PlatformApplication& GetApplication() const noexcept;
        const std::shared_ptr<RhiGpuProfiler>& GetGpuProfiler() const noexcept;
        const RenderSettings& GetRenderSettings() const noexcept;
        TransparencyMethod GetEffectiveTransparency() const noexcept;
        void SetRenderSettings(const RenderSettings& settings) noexcept;
        void SetOverlay(std::unique_ptr<EngineOverlay> overlay) noexcept;
        // Called after the event batch is applied and before gameplay input is routed.
        using InputHandler = std::function<InputCapture(std::span<const PlatformEvent>, const InputState&)>;
        void SetInputHandler(InputHandler handler);
        const InputState& GetInputState() const noexcept;
        const RoutedInput& GetRoutedInput() const noexcept;
        // Call on the owner thread after edits outside normal input or widget invalidation.
        void RequestRedraw() noexcept;
        void ResetFrameTimer() noexcept;
        // Capture inputs on the owner thread. A window renderer must detach before destruction.
        void SubmitWindowFrame(WindowRenderer& renderer, RenderFrameData frame);
        void DetachWindowRenderer(WindowRenderer& renderer) noexcept;
#endif

    private:
        SharedPtr<Scene> GetPresentedScene() const noexcept;

#if LIBE_SERVER
        bool m_exitRequested = false;
#else
        friend class MobileGraphics;
        std::optional<RenderFrameData> CaptureFrame(uint32_t width, uint32_t height, float dpiScale,
            float deltaTime, bool forceRedraw);
        bool TickWindow(const WindowSurface& surface, float deltaTime, bool forceRedraw,
            RhiFrameTimeline timeline = {});
        std::span<const OverlayView> GetFrameViews(Scene& scene, uint32_t width, uint32_t height, float deltaTime,
            std::optional<OverlayView>& gameView);
        bool ApplyFrameInput(uint32_t width, uint32_t height, std::span<const PlatformEvent> events, bool windowed, float dpiScale = 1);

        void TickSimulation(float deltaTime);
        bool ShouldRender(bool force) const noexcept;

        RenderSettings m_renderSettings;
        PlatformApplication m_application;
        WindowRenderer m_renderer;
        std::unique_ptr<RenderThread> m_renderThread;
        std::unique_ptr<EngineOverlay> m_overlay;
        WeakPtr<const CameraComponent> m_gameCamera;
        SharedPtr<GameViewport> m_gameViewport;
        std::vector<SlateColorRect> m_frameDraws;
        FrameTimer m_frameTimer;
        InputState m_inputState;
        InputRouter m_inputRouter;
        RoutedInput m_routedInput;
        InputHandler m_inputHandler;
        bool m_waitForEvents = false;
        bool m_isIdle = false;
#endif
        SharedPtr<Scene> m_scene = MakeShared<Scene>();
        WeakPtr<Scene> m_simulationScene = m_scene;
    };
}
