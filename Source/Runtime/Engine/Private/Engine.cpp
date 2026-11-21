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
                0, 0, 255, 255, 128, 128, 128, 255,
            };
            auto imageTexture = std::make_shared<RhiTexture>();
            imageTexture->Initialize(device, RhiTextureDesc
            {
                .Width = 2,
                .Height = 2,
                .Pixels = std::as_bytes(std::span(imagePixels)),
                .Format = RhiTextureFormat::Rgba8Srgb,
            });
            m_imageWidget = std::make_unique<ImageWidget>(imageTexture, 96, 96);

            // Pinned OFL font bytes make the diagnostic independent of OS fonts and working directory.
            static constexpr uint8_t kDiagnosticFont[]
            {
#include <AbelRegular.inc>
            };
            FontFace font(std::as_bytes(std::span(kDiagnosticFont)));
            const std::array<float, 4> white
            {
                1, 1, 1, 1,
            };
            m_textBlock = std::make_unique<TextBlock>(String(u"libeEngine TextBlock\r\nHello, Slate! 0123"),
                font, 24.0f, white);
            const auto a = font.GetOutline(U'A');
            m_glyphWidgets.push_back(std::make_unique<GlyphWidget>(a, 64.0f, white));
            m_glyphWidgets.push_back(std::make_unique<GlyphWidget>(font.GetOutline(U'O'), 64.0f, white));
            m_glyphWidgets.push_back(std::make_unique<GlyphWidget>(font.GetOutline(U'S'), 64.0f, white));
            // The same outline and GPU cache entry are reused at another display size.
            m_glyphWidgets.push_back(std::make_unique<GlyphWidget>(a, 24.0f, white));
            // Comparison grid below: each row is A/O/S, unhinted left and hinted right.
            for (const auto size :
            {
                12u, 16u, 24u,
            })
            {
                for (const auto codePoint :
                {
                    U'A', U'O', U'S',
                })
                {
                    m_glyphWidgets.push_back(std::make_unique<GlyphWidget>(font.GetOutline(codePoint),
                        static_cast<float>(size), white));
                    m_glyphWidgets.push_back(std::make_unique<GlyphWidget>(font.GetHintedOutline(codePoint, size),
                        static_cast<float>(size), white));
                }
            }

            // Two disjoint 0.1-pixel strips with opposite contour orientation. Their areas
            // must add, rather than cancel or disappear between point samples.
            auto coverageProbe = std::make_shared<GlyphOutline>(GlyphOutline
            {
                .Bounds =
                {
                    0, 0, 1.0f / 16, 1,
                },
                .Curves = std::vector<GlyphCurve>(),
            });
            for (const auto& edge : std::array<std::array<float, 3>, 4>
            {
                std::array<float, 3>
                {
                    0.1f / 16, 0, 1,
                },
                std::array<float, 3>
                {
                    0.2f / 16, 1, 0,
                },
                std::array<float, 3>
                {
                    0.6f / 16, 1, 0,
                },
                std::array<float, 3>
                {
                    0.7f / 16, 0, 1,
                },
            })
            {
                coverageProbe->Curves.push_back(GlyphCurve
                {
                    .Start =
                    {
                        edge[0], edge[1],
                    },
                    .Control =
                    {
                        edge[0], 0.5f,
                    },
                    .End =
                    {
                        edge[0], edge[2],
                    },
                });
            }
            for (auto& band : coverageProbe->Bands)
            {
                band = std::vector<uint32_t>
                {
                    0, 1, 2, 3,
                };
            }
            m_glyphWidgets.push_back(std::make_unique<GlyphWidget>(coverageProbe, 16.0f, white));
            auto evenOddProbe = std::make_shared<GlyphOutline>(*coverageProbe);
            evenOddProbe->EvenOddFill = true;
            m_glyphWidgets.push_back(std::make_unique<GlyphWidget>(evenOddProbe, 16.0f, white));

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
            m_glyphWidgets.clear();
            m_textBlock.reset();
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
        std::vector<SlateColorRect> rectangles
        {
            m_diagnosticBlock.Paint(blockX, blockY),
            m_translucentBlock.Paint(0, 0),
            m_imageWidget->Paint(32, 120),
        };
        constexpr uint32_t kComparisonBegin = 4;
        constexpr uint32_t kProbeBegin = kComparisonBegin + 3 * 3 * 2;
        for (size_t index = 0; index < m_glyphWidgets.size(); ++index)
        {
            const auto item = static_cast<uint32_t>(index);
            const uint32_t x = item >= kProbeBegin ? 8 + (item - kProbeBegin) * 8
                : item < kComparisonBegin ? 32 + item * 48
                : 32 + ((item - kComparisonBegin) / 2 % 3) * 40 + ((item - kComparisonBegin) % 2) * 160;
            const uint32_t y = item < kComparisonBegin || item >= kProbeBegin
                ? 256 : 320 + ((item - kComparisonBegin) / 6) * 32;
            rectangles.push_back(m_glyphWidgets[index]->Paint(x, y));
        }
        // A clipped copy must use the same source coordinates as the corresponding full O.
        rectangles.push_back(m_glyphWidgets[1]->Paint(surface.Width > 18 ? surface.Width - 18 : 0, 256));
        const auto textRectangles = m_textBlock->Paint(320, 32);
        rectangles.insert(rectangles.end(), textRectangles.begin(), textRectangles.end());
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
        m_glyphWidgets.clear();
        m_textBlock.reset();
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
