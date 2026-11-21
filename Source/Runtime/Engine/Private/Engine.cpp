#include "Engine.h"
#include "FontFace.h"
#include "CameraComponent.h"
#include "DebugCameraMovementComponent.h"
#include <algorithm>
#include <cmath>
#include <chrono>
#include <thread>

namespace libe
{
    void Engine::Initialize(const WindowDesc& desc)
    {
        m_application.OpenWindow(desc);
        try
        {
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
            m_fpsText = std::make_unique<TextBlock>(String(u"FPS: --"), *m_uiFont, 24.0f,
                std::array<float, 4>
                {
                    1, 1, 1, 1,
                });

            m_triangleActor = m_scene.CreateActor();
            m_scene.FindActor(m_triangleActor)->SetTransform(TransformF
            {
                .Position = Vector3F(0.1f, 0.05f, 0.0f),
                .Rotation = QuaternionF::Identity(),
                .Scale = Vector3F(0.8f, 0.8f, 1.0f),
            });
            m_cameraActor = m_scene.CreateActor();
            auto* cameraActor = m_scene.FindActor(m_cameraActor);
            cameraActor->SetTransform(TransformF
            {
                .Position = Vector3F(0.2f, 0.1f, 1.0f),
                .Rotation = QuaternionF::Identity(),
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
            m_scene.Clear();
            m_triangleActor = ActorHandle();
            m_cameraActor = ActorHandle();
            m_cameraComponent = ComponentHandle();
            m_cameraMovement = ComponentHandle();
            auto& target = m_renderContext.GetSwapchain();
            target.CancelFrame();
            m_fpsText.reset();
            m_uiFont.reset();
            m_slateRenderer.Shutdown();
            m_simpleRenderer.Shutdown();
            m_renderContext.Shutdown();
            m_application.CloseWindow();
            throw;
        }
    }

    bool Engine::Tick()
    {
        const bool waitForEvents = m_waitForEvents;
        const bool isOpen = waitForEvents ? m_application.WaitForEvents() : m_application.PollEvents();
        const auto events = m_application.TakeEvents();
        m_inputState.BeginFrame();
        m_inputState.Apply(events);
        const InputCapture capture = m_inputHandler ? m_inputHandler(events, m_inputState) : InputCapture();
        m_routedInput = m_inputRouter.Route(m_inputState, capture);
        if (!isOpen)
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
        auto* inputActor = m_scene.FindActor(m_cameraActor);
        auto* movement = inputActor == nullptr ? nullptr
            : inputActor->FindComponent<DebugCameraMovementComponent>(m_cameraMovement);
        if (movement != nullptr)
        {
            movement->SetInput(m_routedInput.Keyboard);
        }

        m_scene.Tick(deltaTime);
        m_waitForEvents = false;
        const auto surface = m_application.GetWindowSurface();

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

        const auto* triangle = m_scene.FindActor(m_triangleActor);
        const auto* cameraActor = m_scene.FindActor(m_cameraActor);
        const auto* camera = cameraActor == nullptr ? nullptr
            : cameraActor->FindComponent<CameraComponent>(m_cameraComponent);
        if (triangle != nullptr && camera != nullptr)
        {
            const RhiViewport viewport
            {
                .Width = surface.Width,
                .Height = surface.Height,
            };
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
        const auto textWidth = static_cast<int32_t>(std::ceil(m_fpsText->GetSize()[0]));
        const auto textX = std::max(0, static_cast<int32_t>(surface.Width) - kMargin - textWidth);
        const auto rectangles = m_fpsText->Paint(textX, kMargin);
        m_slateRenderer.Record(&target, surface.Width, surface.Height, rectangles);
        target.Present();

        const auto presentedAt = std::chrono::steady_clock::now();
        const double sampleSeconds = std::chrono::duration<double>(presentedAt - m_fpsSampleStart).count();
        ++m_presentedFrames;
        if (sampleSeconds >= 0.5)
        {
            const auto text = String::Format(u"FPS: {:.1f}", m_presentedFrames / sampleSeconds);
            if (text != m_fpsText->GetText())
            {
                m_fpsText = std::make_unique<TextBlock>(text, *m_uiFont, 24.0f,
                    std::array<float, 4>
                    {
                        1, 1, 1, 1,
                    });
            }

            m_fpsSampleStart = presentedAt;
            m_presentedFrames = 0;
        }

        // Bootstrap frame pacing also bounds work on backends without a blocking present.
        constexpr auto kFrameInterval = std::chrono::duration_cast<std::chrono::steady_clock::duration>(
            std::chrono::duration<double>(1.0 / 60.0));
        std::this_thread::sleep_until(frameStart + kFrameInterval);
        return true;
    }

    Scene& Engine::GetScene() noexcept
    {
        return m_scene;
    }

    const Scene& Engine::GetScene() const noexcept
    {
        return m_scene;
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
        m_scene.Clear();
        m_triangleActor = ActorHandle();
        m_cameraActor = ActorHandle();
        m_cameraComponent = ComponentHandle();
        m_cameraMovement = ComponentHandle();
        auto& target = m_renderContext.GetSwapchain();
        target.CancelFrame();
        m_fpsText.reset();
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
