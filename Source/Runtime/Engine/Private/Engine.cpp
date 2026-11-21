#include "Engine.h"
#include "RhiTexture.h"
#include "FontFace.h"
#include "CameraComponent.h"
#include "DebugCameraMovementComponent.h"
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
            const std::array<uint8_t, 16> imagePixels
            {
                255, 0, 0, 255, 0, 255, 0, 255,
                0, 0, 255, 255, 255, 255, 255, 255,
            };
            auto imageTexture = std::make_shared<RhiTexture>();
            imageTexture->Initialize(device, RhiTextureDesc
            {
                .Width = 2,
                .Height = 2,
                .Pixels = std::as_bytes(std::span(imagePixels)),
            });
            m_imageWidget = std::make_unique<ImageWidget>(imageTexture, 96, 96);

            // Pinned OFL font bytes make the diagnostic independent of OS fonts and working directory.
            static constexpr uint8_t kDiagnosticFont[]
            {
#include <AbelRegular.inc>
            };
            FontFace font(std::as_bytes(std::span(kDiagnosticFont)));
            const auto glyph = font.Rasterize(U'A', 64);
            const uint32_t glyphWidth = glyph.Width + 2;
            const uint32_t glyphHeight = glyph.Height + 2;
            const std::vector<std::byte> emptyPixels(static_cast<size_t>(glyphWidth) * glyphHeight * 4);
            auto glyphTexture = std::make_shared<RhiTexture>();
            glyphTexture->Initialize(device, RhiTextureDesc
            {
                .Width = glyphWidth,
                .Height = glyphHeight,
                .Pixels = emptyPixels,
            });
            std::vector<uint8_t> glyphPixels(glyph.Coverage.size() * 4, 255);
            for (size_t index = 0; index < glyph.Coverage.size(); ++index)
            {
                glyphPixels[index * 4 + 3] = static_cast<uint8_t>(glyph.Coverage[index]);
            }
            glyphTexture->Update(RhiTextureRegion
            {
                .X = 1,
                .Y = 1,
                .Width = glyph.Width,
                .Height = glyph.Height,
                .Pixels = std::as_bytes(std::span(glyphPixels)),
            });
            m_glyphWidget = std::make_unique<ImageWidget>(glyphTexture, glyphWidth, glyphHeight);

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
            auto& target = m_renderContext.GetSwapchain();
            target.CancelFrame();
            m_glyphWidget.reset();
            m_imageWidget.reset();
            m_slateRenderer.Shutdown();
            m_simpleRenderer.Shutdown();
            m_renderContext.Shutdown();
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

        const uint32_t blockX = surface.Width / 2;
        const uint32_t blockY = surface.Height / 2 > 60 ? surface.Height / 2 - 60 : 0;
        const std::array<SlateColorRect, 4> rectangles
        {
            m_diagnosticBlock.Paint(blockX, blockY),
            m_translucentBlock.Paint(0, 0),
            m_imageWidget->Paint(32, 120),
            m_glyphWidget->Paint(32, 256),
        };
        m_slateRenderer.Record(&target, surface.Width, surface.Height, rectangles);
        target.Present();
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
        m_glyphWidget.reset();
        m_imageWidget.reset();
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
