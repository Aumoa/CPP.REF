#include "Engine.h"
#include "StaticMeshComponent.h"
#include <array>
#include <chrono>
#include <thread>

namespace libe
{
    Engine::~Engine() noexcept
    {
        Shutdown();
    }

    void Engine::Initialize(const WindowDesc& desc)
    {
        m_application.OpenWindow(desc);
        try
        {
            if (!m_scene)
            {
                m_scene = MakeShared<Scene>();
            }

            m_renderer.Initialize(m_application.GetWindowSurface());
            m_frameTimer.Reset();
            m_waitForEvents = false;
        }
        catch (...)
        {
            Shutdown();
            throw;
        }
    }

    bool Engine::Tick()
    {
        const bool waitForEvents = m_waitForEvents && !(m_overlay && m_overlay->HasAdditionalWindows());
        const bool isOpen = waitForEvents ? m_application.WaitForEvents() : m_application.PollEvents();
        const auto events = m_application.TakeEvents();
        if (!isOpen)
        {
            if (m_overlay)
            {
                m_overlay->OnMainWindowClose();
            }
            return false;
        }
        if (!m_scene)
        {
            return false;
        }

        const auto surface = m_application.GetWindowSurface();
        if (m_overlay)
        {
            m_overlay->Arrange(surface.Width, surface.Height);
        }

        m_inputState.BeginFrame();
        m_inputState.Apply(events);
        InputCapture capture = m_overlay ? m_overlay->HandleInput(events) : InputCapture();
        if (m_overlay)
        {
            m_application.SetMouseCursor(m_overlay->GetMouseCursor());
        }
        if (m_inputHandler)
        {
            const auto applicationCapture = m_inputHandler(events, m_inputState);
            capture.Keyboard |= applicationCapture.Keyboard;
            capture.Mouse |= applicationCapture.Mouse;
        }

        m_routedInput = m_inputRouter.Route(m_inputState, capture);
        if (!m_scene)
        {
            return false;
        }

        if (waitForEvents)
        {
            m_frameTimer.Reset();
        }

        const float deltaTime = m_frameTimer.Advance();
        m_scene->Tick(deltaTime);
        if (!m_scene)
        {
            return false;
        }

        const bool presentedAdditional = m_overlay && m_overlay->TickAdditionalWindows(deltaTime);
        m_waitForEvents = surface.Width == 0 || surface.Height == 0;
        if (m_waitForEvents)
        {
            if (!presentedAdditional && m_overlay && m_overlay->HasAdditionalWindows())
            {
                // Linux windows can have independent X11 event sources.
                std::this_thread::sleep_for(std::chrono::milliseconds(16));
            }
            return true;
        }

        const auto views = m_overlay ? m_overlay->UpdateViews(m_inputState, deltaTime) : std::span<const OverlayView>();
        const auto draws = m_overlay ? m_overlay->Paint() : std::span<const SlateColorRect>();
        m_renderer.Render(surface, *m_scene, views, draws);
        return true;
    }

    void WindowRenderer::Initialize(const WindowSurface& surface)
    {
        m_renderContext.Initialize(surface);
        m_skyRenderer.Initialize(m_renderContext.GetDevice());
        m_slateRenderer.Initialize(m_renderContext.GetDevice());
    }

    void WindowRenderer::Render(const WindowSurface& surface, Scene& scene, std::span<const OverlayView> views,
        std::span<const SlateColorRect> draws)
    {
        const std::array<float, 4> color
        {
            0, 0, 0, 1,
        };

        auto& target = m_renderContext.GetSwapchain();
        target.BeginFrame(surface.Width, surface.Height, color);
        m_staticMeshRenderer.RemoveExpiredMeshes();

        for (const auto& overlayView : views)
        {
            const auto& view = overlayView.View;
            m_skyRenderer.Record(target, view.GetViewport(), view.GetViewMatrix(), view.GetProjectionMatrix());
            if (overlayView.ShowsGroundGrid)
            {
                m_groundGridRenderer.Record(m_renderContext.GetDevice(), target, view.GetViewport(),
                    view.GetViewMatrix(), view.GetProjectionMatrix(), view.GetPosition());
            }

            scene.ForEachActor([&](const Actor& actor)
            {
                if (!actor.IsActive())
                {
                    return;
                }

                actor.ForEachComponent([&](const Component& component)
                {
                    if (const auto* staticMesh = dynamic_cast<const StaticMeshComponent*>(&component))
                    {
                        if (const auto mesh = staticMesh->GetMesh())
                        {
                            m_staticMeshRenderer.Record(m_renderContext.GetDevice(), target, view.GetViewport(),
                                *mesh, view.GetLocalToClip(actor.GetTransform().GetMatrix()));
                        }
                    }
                });
            });
        }

        m_slateRenderer.Record(&target, surface.Width, surface.Height, draws);
        target.Present();
    }

    SharedPtr<Scene> Engine::GetScene() noexcept
    {
        return m_scene;
    }

    SharedPtr<const Scene> Engine::GetScene() const noexcept
    {
        return m_scene;
    }

    const PlatformApplication& Engine::GetApplication() const noexcept
    {
        return m_application;
    }

    void Engine::SetOverlay(std::unique_ptr<EngineOverlay> overlay) noexcept
    {
        m_application.SetMouseCursor(MouseCursor::Arrow);
        m_overlay = std::move(overlay);
    }

    void Engine::SetInputHandler(InputHandler handler)
    {
        m_inputHandler = std::move(handler);
    }

    const InputState& Engine::GetInputState() const noexcept
    {
        return m_inputState;
    }

    const RoutedInput& Engine::GetRoutedInput() const noexcept
    {
        return m_routedInput;
    }

    void Engine::Shutdown() noexcept
    {
        m_overlay.reset();
        m_scene.Destroy();
        m_scene.Reset();
        m_renderer.Shutdown();
        m_application.CloseWindow();
        m_inputState = InputState();
        m_inputRouter = InputRouter();
        m_routedInput = RoutedInput();
        m_inputHandler = nullptr;
    }

    void WindowRenderer::Shutdown() noexcept
    {
        auto& target = m_renderContext.GetSwapchain();
        target.CancelFrame();
        m_staticMeshRenderer.Shutdown();
        m_slateRenderer.Shutdown();
        m_groundGridRenderer.Shutdown();
        m_skyRenderer.Shutdown();
        m_renderContext.Shutdown();
    }
}
