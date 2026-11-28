#include "Engine.h"
#include "FontFace.h"
#include "CameraComponent.h"
#include "DebugCameraMovementComponent.h"
#include <algorithm>
#include <cmath>
#include <chrono>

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

            const std::array<RhiVertex, 3> vertices
            {
                RhiVertex
                {
                    {
                        0.0f, 0.65f, 0.0f,
                    },
                    {
                        1.0f, 0.0f, 0.0f,
                    },
                },
                RhiVertex
                {
                    {
                        0.65f, -0.65f, 0.0f,
                    },
                    {
                        0.0f, 1.0f, 0.0f,
                    },
                },
                RhiVertex
                {
                    {
                        -0.65f, -0.65f, 0.0f,
                    },
                    {
                        0.0f, 0.0f, 1.0f,
                    },
                },
            };
            m_renderContext.Initialize(m_application.GetWindowSurface());
            auto& device = m_renderContext.GetDevice();
            m_simpleRenderer.Initialize(device, vertices);
            m_slateRenderer.Initialize(device);
            // Keep the face cache alive as FPS strings change; no installed font is required.
            static constexpr uint8_t kDiagnosticFont[]
            {
#include <AbelRegular.inc>
            };
            m_uiFont = std::make_shared<FontFace>(std::as_bytes(std::span(kDiagnosticFont)));
            m_fpsText = MakeShared<TextBlock>(String(u"FPS: --"), m_uiFont, 16.0f,
                std::array<float, 4>
                {
                    1, 1, 1, 1,
                });

            const auto triangleActor = m_scene->CreateActor();
            m_triangleActor = triangleActor;
            triangleActor->SetTransform(Transformf
            {
                .Position = Vector3f(0.1f, 0.05f, 0.0f),
                .Rotation = Quaternionf::Identity(),
                .Scale = Vector3f(0.8f, 0.8f, 1.0f),
            });
            const auto cameraActor = m_scene->CreateActor();
            cameraActor->SetTransform(Transformf
            {
                .Position = Vector3f(0.2f, 0.1f, 1.0f),
                .Rotation = Quaternionf::Identity(),
            });
            m_cameraComponent = cameraActor->AddComponent<CameraComponent>(Camera
            {
                .Projection = CameraProjection::Perspective,
                .VerticalFovRadians = std::numbers::pi_v<float> / 2.0f,
            });
            m_cameraMovement = cameraActor->AddComponent<DebugCameraMovementComponent>();
            m_frameTimer.Reset();
            m_fpsSampleStart = std::chrono::steady_clock::now();
            m_presentedFrames = 0;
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
        const bool waitForEvents = m_waitForEvents;
        const bool isOpen = waitForEvents ? m_application.WaitForEvents() : m_application.PollEvents();
        const auto events = m_application.TakeEvents();
        if (!isOpen || !m_scene)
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

        const auto frameStart = std::chrono::steady_clock::now();
        if (waitForEvents)
        {
            m_frameTimer.Reset();
            m_fpsSampleStart = frameStart;
            m_presentedFrames = 0;
        }

        const float deltaTime = m_frameTimer.Advance();
        if (auto movement = m_cameraMovement.Lock())
        {
            movement->SetInput(m_routedInput.Keyboard);
        }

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

        const RhiViewport fullViewport
        {
            .Width = surface.Width,
            .Height = surface.Height,
        };
        const auto viewport = m_overlay ? m_overlay->GetSceneViewport() : fullViewport;
        const SharedPtr<const Actor> triangle = m_triangleActor.Lock();
        const SharedPtr<const CameraComponent> camera = m_cameraComponent.Lock();
        if (triangle && camera && !viewport.IsEmpty())
        {
            const auto view = camera->CreateRenderView(viewport);
            const RenderTriangle scene
            {
                .LocalToWorld = triangle->GetTransform().GetMatrix(),
                .ViewProjection = view.GetViewProjectionMatrix(),
                .Viewport = view.GetViewport(),
            };
            m_simpleRenderer.Record(target, scene);
        }

        constexpr int32_t kMargin = 16;
        const auto textSize = m_fpsText->GetSize();
        const auto textWidth = static_cast<int32_t>(std::ceil(textSize[0]));
        if (viewport.Width >= textWidth + 2u * kMargin && viewport.Height >= textSize[1] + 2 * kMargin)
        {
            const auto textX = static_cast<int32_t>(viewport.X + viewport.Width) - kMargin - textWidth;
            const auto textY = static_cast<int32_t>(viewport.Y) + kMargin;
            m_slateRenderer.Record(&target, surface.Width, surface.Height, m_fpsText->Paint(textX, textY));
        }
        if (m_overlay)
        {
            m_slateRenderer.Record(&target, surface.Width, surface.Height, m_overlay->Paint());
        }

        target.Present();

        const auto presentedAt = std::chrono::steady_clock::now();
        const double sampleSeconds = std::chrono::duration<double>(presentedAt - m_fpsSampleStart).count();
        ++m_presentedFrames;
        if (sampleSeconds >= 0.5)
        {
            m_fpsText->SetText(String::Format(u"FPS: {:.0f}", m_presentedFrames / sampleSeconds));

            m_fpsSampleStart = presentedAt;
            m_presentedFrames = 0;
        }

        return true;
    }

    SharedPtr<Scene> Engine::GetScene() noexcept
    {
        return m_scene;
    }

    SharedPtr<const Scene> Engine::GetScene() const noexcept
    {
        return m_scene;
    }

    const std::shared_ptr<FontFace>& Engine::GetUiFont() const noexcept
    {
        return m_uiFont;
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
        m_triangleActor.Reset();
        m_cameraComponent.Reset();
        m_cameraMovement.Reset();
        auto& target = m_renderContext.GetSwapchain();
        target.CancelFrame();
        m_fpsText.Destroy();
        m_fpsText.Reset();
        m_uiFont.reset();
        m_slateRenderer.Shutdown();
        m_simpleRenderer.Shutdown();
        m_renderContext.Shutdown();
        m_application.CloseWindow();
        m_inputState = InputState();
        m_inputRouter = InputRouter();
        m_routedInput = RoutedInput();
        m_inputHandler = nullptr;
    }
}
