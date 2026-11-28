#include "Engine.h"
#include "DirectionalLightComponent.h"
#include "StaticMeshComponent.h"
#include <array>
#include <stdexcept>
#include <vector>

namespace libe
{
    namespace
    {
        DirectionalLight FindDirectionalLight(const Scene& scene)
        {
            std::optional<DirectionalLight> light;
            scene.ForEachActor([&](const Actor& actor)
            {
                if (light || !actor.IsActive())
                {
                    return;
                }
                if (const auto component = actor.GetComponent<DirectionalLightComponent>())
                {
                    // The light shines along local -Z. Shading uses the direction toward its source.
                    light = DirectionalLight
                    {
                        .TowardLight = actor.GetTransform().Rotation.RotateVector(Vector3f(0.0f, 0.0f, 1.0f)),
                        .Radiance = component->GetColor() * component->GetIntensity(),
                    };
                }
            });
            return light.value_or(DirectionalLight());
        }
    }

    Engine::~Engine() noexcept
    {
        Shutdown();
    }

    void Engine::Initialize(const WindowDesc& desc)
    {
        m_application.OpenWindow(desc);
        try
        {
            m_renderContext.Initialize(m_application.GetWindowSurface());
            InitializeRenderers();
            m_frameTimer.Reset();
            m_waitForEvents = false;
        }
        catch (...)
        {
            Shutdown();
            throw;
        }
    }

    void Engine::InitializeOffscreen()
    {
        try
        {
            m_renderContext.InitializeOffscreen();
            InitializeRenderers();
        }
        catch (...)
        {
            Shutdown();
            throw;
        }
    }

    std::vector<uint8_t> Engine::TickOffscreen(uint32_t width, uint32_t height, float deltaTime,
        std::span<const PlatformEvent> events)
    {
        auto& target = m_renderContext.GetOffscreenTarget();
        const std::array<float, 4> clearColor
        {
            0, 0, 0, 1,
        };
        target.BeginFrame(width, height, clearColor);
        try
        {
            if (!m_scene || !ApplyFrameInput(width, height, events, false))
            {
                throw std::logic_error("An offscreen frame requires a live scene.");
            }

            m_scene->Tick(deltaTime);
            if (!m_scene)
            {
                throw std::logic_error("The scene was destroyed during the offscreen frame.");
            }

            RecordFrame(target, width, height, deltaTime);
            return target.ReadPixels();
        }
        catch (...)
        {
            target.CancelFrame();
            throw;
        }
    }

    void Engine::InitializeRenderers()
    {
        if (!m_scene)
        {
            m_scene = MakeShared<Scene>();
        }

        m_skyRenderer.Initialize(m_renderContext.GetDevice());
        m_slateRenderer.Initialize(m_renderContext.GetDevice());
    }

    bool Engine::Tick()
    {
        const bool waitForEvents = m_waitForEvents;
        const bool isOpen = waitForEvents ? m_application.WaitForEvents() : m_application.PollEvents();
        const auto events = m_application.TakeEvents();
        if (!isOpen || !m_scene)
        {
            return false;
        }

        const auto surface = m_application.GetWindowSurface();
        if (!ApplyFrameInput(surface.Width, surface.Height, events, true))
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

        m_waitForEvents = false;
        if (surface.Width == 0 || surface.Height == 0)
        {
            m_waitForEvents = true;
            return true;
        }

        const std::array<float, 4> color
        {
            0, 0, 0, 1,
        };

        auto& target = m_renderContext.GetSwapchain();
        target.BeginFrame(surface.Width, surface.Height, color);
        try
        {
            RecordFrame(target, surface.Width, surface.Height, deltaTime);
            target.Present();
        }
        catch (...)
        {
            target.CancelFrame();
            throw;
        }

        return true;
    }

    bool Engine::ApplyFrameInput(uint32_t width, uint32_t height, std::span<const PlatformEvent> events, bool windowed)
    {
        if (m_overlay)
        {
            m_overlay->Arrange(width, height);
        }

        m_inputState.BeginFrame();
        m_inputState.Apply(events);
        InputCapture capture = m_overlay ? m_overlay->HandleInput(events) : InputCapture();
        if (windowed && m_overlay)
        {
            m_application.SetMouseCursor(m_overlay->GetMouseCursor());
        }
        if (windowed)
        {
            m_application.SetMouseLook(width != 0 && height != 0 && m_overlay && m_overlay->WantsMouseLook());
            m_application.SetTextInputArea(m_overlay ? m_overlay->GetTextInputArea() : std::nullopt);
        }
        if (m_inputHandler)
        {
            const auto applicationCapture = m_inputHandler(events, m_inputState);
            capture.Keyboard |= applicationCapture.Keyboard;
            capture.Mouse |= applicationCapture.Mouse;
        }

        m_routedInput = m_inputRouter.Route(m_inputState, capture);
        return static_cast<bool>(m_scene);
    }

    void Engine::RecordFrame(RhiFrame& target, uint32_t width, uint32_t height, float deltaTime)
    {
        m_staticMeshRenderer.RemoveExpiredMeshes();

        if (m_overlay)
        {
            if (const auto overlayView = m_overlay->UpdateView(m_inputState, deltaTime))
            {
                const auto& view = overlayView->View;
                const auto light = FindDirectionalLight(*m_scene);
                m_skyRenderer.Record(target, view.GetViewport(), view.GetViewMatrix(), view.GetProjectionMatrix(),
                    light.TowardLight, light.Radiance);
                if (overlayView->ShowsGroundGrid)
                {
                    m_groundGridRenderer.Record(m_renderContext.GetDevice(), target, view.GetViewport(),
                        view.GetViewMatrix(), view.GetProjectionMatrix(), view.GetPosition());
                }

                std::vector<StaticMeshInstance> instances;
                m_scene->ForEachActor([&](const Actor& actor)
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
                                instances.push_back(StaticMeshInstance
                                {
                                    .Mesh = mesh->AsRef(),
                                    .Transform = actor.GetTransform(),
                                });
                            }
                        }
                    });
                });
                m_staticMeshRenderer.Record(m_renderContext.GetDevice(), target, view.GetViewport(),
                    instances, view.GetViewProjectionMatrix(), light);
            }
            m_slateRenderer.Record(&target, width, height, m_overlay->Paint());
        }
    }

    SharedPtr<Scene> Engine::GetScene() noexcept
    {
        return m_scene;
    }

    SharedPtr<const Scene> Engine::GetScene() const noexcept
    {
        return m_scene;
    }

    void Engine::SetOverlay(std::unique_ptr<EngineOverlay> overlay) noexcept
    {
        m_application.SetMouseLook(false);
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
        auto& target = m_renderContext.GetSwapchain();
        target.CancelFrame();
        m_renderContext.GetOffscreenTarget().CancelFrame();
        m_staticMeshRenderer.Shutdown();
        m_slateRenderer.Shutdown();
        m_groundGridRenderer.Shutdown();
        m_skyRenderer.Shutdown();
        m_renderContext.Shutdown();
        m_application.CloseWindow();
        m_inputState = InputState();
        m_inputRouter = InputRouter();
        m_routedInput = RoutedInput();
        m_inputHandler = nullptr;
    }
}
