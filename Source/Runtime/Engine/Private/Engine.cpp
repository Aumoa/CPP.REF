#include <Engine.h>
#include <CameraComponent.h>
#include <DebugCameraMovementComponent.h>
#include <TriangleVertex.h>
#include <TrianglePixel.h>
#include <chrono>
#include <thread>

namespace libe
{
    void Engine::Initialize(const WindowDesc& desc)
    {
        m_application.OpenWindow(desc);
        try
        {
            m_graphicsDevice.Initialize(m_application.GetWindowSurface());
            m_swapchain.Initialize(m_graphicsDevice);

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
            const RhiGraphicsDesc graphics
            {
                vertices, std::as_bytes(std::span(shaders::kTriangleVertex)),
                std::as_bytes(std::span(shaders::kTrianglePixel)),
            };
            m_swapchain.InitializeGraphics(graphics);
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
            m_waitForEvents = false;
        }
        catch (...)
        {
            m_scene.Clear();
            m_triangleActor = ActorHandle();
            m_cameraActor = ActorHandle();
            m_cameraComponent = ComponentHandle();
            m_cameraMovement = ComponentHandle();
            m_swapchain.Shutdown();
            m_graphicsDevice.Shutdown();
            m_application.CloseWindow();
            throw;
        }
    }

    bool Engine::Tick()
    {
        const bool waitForEvents = m_waitForEvents && !m_scene.HasTickableObjects();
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

        if (waitForEvents)
        {
            m_frameTimer.Reset();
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
        m_waitForEvents = true;
        const auto surface = m_application.GetWindowSurface();

        if (surface.Width == 0 || surface.Height == 0)
        {
            if (m_scene.HasTickableObjects())
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }

            return true;
        }

        // A size-dependent diagnostic color distinguishes fresh output from compositor scaling.
        const std::array<float, 4> color
        {
            0.0f, surface.Width < 1000 ? 1.0f : 0.0f, 1.0f, 1.0f,
        };

        const auto* triangle = m_scene.FindActor(m_triangleActor);
        if (triangle == nullptr)
        {
            m_swapchain.ClearAndPresent(surface.Width, surface.Height, color);
            return true;
        }

        const auto* cameraActor = m_scene.FindActor(m_cameraActor);
        const auto* camera = cameraActor == nullptr ? nullptr
            : cameraActor->FindComponent<CameraComponent>(m_cameraComponent);
        if (camera == nullptr)
        {
            m_swapchain.ClearAndPresent(surface.Width, surface.Height, color);
            return true;
        }

        const RhiViewport viewport
        {
            .Width = surface.Width,
            .Height = surface.Height,
        };
        const auto view = camera->CreateRenderView(viewport);
        const auto matrix = view.GetLocalToClip(triangle->GetTransform().GetMatrix());
        RhiDrawCommand draw
        {
            .LocalToClip =
            {
            },
            .VertexCount = 3,
            .Viewport = view.GetViewport(),
        };
        for (std::size_t row = 0; row < 4; ++row)
        {
            for (std::size_t column = 0; column < 4; ++column)
            {
                draw.LocalToClip[row * 4 + column] = matrix[row][column];
            }
        }

        m_swapchain.DrawAndPresent(surface.Width, surface.Height, color, draw);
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
        m_swapchain.Shutdown();
        m_graphicsDevice.Shutdown();
        m_application.CloseWindow();
        m_inputState = InputState();
        m_inputRouter = InputRouter();
        m_routedInput = RoutedInput();
        m_inputHandler = nullptr;
    }
}
