#include "Engine.h"
#include "BuildConfig.h"
#include "PlatformDefines.h"
#if !LIBE_SERVER
#include "CameraComponent.h"
#include "DirectionalLightComponent.h"
#include "ProjectedDecalComponent.h"
#include "RenderThread.h"
#include "RhiPreparationTimer.h"
#include "SkeletalMeshComponent.h"
#include "StaticMeshComponent.h"
#include <algorithm>
#include <array>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>
#endif

namespace libe
{
    Engine::Engine() = default;

    Engine::~Engine() noexcept
    {
        Shutdown();
    }

#if LIBE_SERVER
    void Engine::Tick(float deltaTime)
    {
        if (const auto scene = m_simulationScene.Lock())
        {
            scene->Tick(deltaTime);
        }
    }

    void Engine::RequestExit() noexcept
    {
        m_exitRequested = true;
    }

    bool Engine::IsExitRequested() const noexcept
    {
        return m_exitRequested;
    }
#else
    namespace
    {
        DirectionalLight FindDirectionalLight(const Scene& scene)
        {
            std::optional<DirectionalLight> light;
            scene.ForEachActor([&](const Actor& actor)
            {
                if (light || !actor.IsActiveInHierarchy())
                {
                    return;
                }
                if (const auto component = actor.GetComponent<DirectionalLightComponent>())
                {
                    // The light shines along local -Z. Shading uses the direction toward its source.
                    light = DirectionalLight
                    {
                        .TowardLight = actor.GetWorldRotation().RotateVector(Vector3f(0.0f, 0.0f, 1.0f)),
                        .Radiance = component->GetColor() * component->GetIntensity(),
                    };
                }
            });
            return light.value_or(DirectionalLight());
        }
    }

    RenderFrameData CaptureRenderFrame(uint32_t width, uint32_t height, const Scene& scene,
        std::span<const OverlayView> views, std::span<const SlateColorRect> draws,
        const Actor* outlinedActor, const RenderSettings& settings, float deltaTime)
    {
        RenderFrameData frame
        {
            .Width = width,
            .Height = height,
            .Views = std::vector<OverlayView>(views.begin(), views.end()),
            .Draws = std::vector<SlateColorRect>(draws.begin(), draws.end()),
            .Meshes = {},
            .Light = {},
            .Settings = settings,
            .DeltaTime = deltaTime,
        };
        if (views.empty())
        {
            return frame;
        }

        const auto previewView = std::ranges::find_if(views, [](const OverlayView& view)
        {
            return view.AnimationPreviewSeconds.has_value();
        });
        const float previewSeconds = previewView == views.end() ? 0.0f : *previewView->AnimationPreviewSeconds;
        const double sceneSeconds = previewView == views.end() ? scene.GetPlayTimeSeconds() : previewSeconds;
        frame.Light = FindDirectionalLight(scene);
        uint32_t nextFaceShadowGroup = 0;
        std::vector<std::pair<const StaticMeshComponent*, std::size_t>> receiverIndices;
        std::vector<std::pair<const StaticMeshComponent*, ProjectedDecal>> decals;
        scene.ForEachActor([&](const Actor& actor)
        {
            if (!actor.IsActiveInHierarchy())
            {
                return;
            }

            const auto outlineGroup = frame.Meshes.size();
            std::optional<Matrix4x4f> worldMatrix;
            uint32_t faceShadowGroup = 0;
            actor.ForEachComponent([&](const Component& component)
            {
                std::shared_ptr<const MeshGeometry> geometry;
                std::shared_ptr<const DynamicMeshSnapshot> dynamic;
                std::shared_ptr<const MeshDeformationSource> deformationSource;
                std::shared_ptr<const MeshDeformation> deformation;
                SharedPtr<Material> material;
                const MeshViewFilter* viewFilter = nullptr;
                const auto* staticMesh = dynamic_cast<const StaticMeshComponent*>(&component);
                if (staticMesh)
                {
                    if (const auto mesh = staticMesh->GetMesh())
                    {
                        geometry = mesh->GetData();
                    }
                    else if ((dynamic = staticMesh->GetDynamicMesh()))
                    {
                        geometry = std::shared_ptr<const MeshGeometry>(dynamic->Source, &dynamic->Source->Geometry);
                    }
                    material = staticMesh->GetMaterial();
                    viewFilter = &staticMesh->GetViewFilter();
                }
                else if (const auto* skeletalMesh = dynamic_cast<const SkeletalMeshComponent*>(&component))
                {
                    deformationSource = skeletalMesh->GetDeformationSource();
                    if (deformationSource)
                    {
                        geometry = deformationSource->BindGeometry;
                        deformation = skeletalMesh->GetDeformation();
                        material = skeletalMesh->GetMaterial();
                        viewFilter = &skeletalMesh->GetViewFilter();
                    }
                }
                else if (const auto* decal = dynamic_cast<const ProjectedDecalComponent*>(&component))
                {
                    const auto& projection = decal->GetWorldToProjector();
                    if (decal->IsEnabled() && projection)
                    {
                        if (const auto receiver = decal->GetReceiver())
                        {
                            decals.emplace_back(receiver.Get(), ProjectedDecal
                            {
                                .ReceiverIndex = 0,
                                .WorldToProjector = *projection,
                                .Material = decal->GetMaterial(),
                            });
                        }
                    }
                }
                if (!geometry)
                {
                    return;
                }

                const auto visibility = viewFilter->GetVisibility();
                const bool isCameraOnly = visibility == MeshViewVisibility::OnlyInCamera;
                std::vector<uint8_t> visibleInViews;
                if (visibility != MeshViewVisibility::Default)
                {
                    const auto camera = viewFilter->GetCamera();
                    const auto* source = camera.Get();
                    if (source)
                    {
                        visibleInViews.reserve(views.size());
                        std::size_t visibleCount = 0;
                        for (const auto& view : views)
                        {
                            const bool visible = source->IsSourceOf(view.View) == isCameraOnly;
                            visibleInViews.push_back(visible);
                            visibleCount += visible;
                        }
                        if (isCameraOnly && visibleCount == 0)
                        {
                            return;
                        }
                        if (visibleCount == views.size())
                        {
                            visibleInViews.clear();
                        }
                    }
                    else if (isCameraOnly)
                    {
                        return;
                    }
                }
                if (frame.Meshes.size() == outlineGroup && actor.GetParent())
                {
                    worldMatrix = actor.GetWorldMatrix();
                }

                std::optional<StaticMeshSurface> surface;
                if (material)
                {
                    if (const auto shader = material->GetShader().AsPtr())
                    {
                        surface = StaticMeshSurface
                        {
                            .PixelShader = shader->GetPixelShaderData(),
                            .VertexShader = shader->GetVertexShaderData(),
                            .DeformationShader = shader->GetDeformationShaderData(),
                            .Values = material->GetValues(),
                            .Reflectance = material->GetReflectance(),
                            .RayId = shader->GetRayId(),
                            .SamplesBaseColorTexture = shader->SamplesBaseColorTexture(),
                            .BaseColorTexture = shader->SamplesBaseColorTexture() ? material->GetBaseColorTexture() : nullptr,
                            .IsTranslucent = shader->IsTranslucent(),
                            .SamplesOpaqueScene = shader->SamplesOpaqueScene(),
                            .HasSecondaryRayEntry = shader->HasSecondaryRayEntry(),
                            .IsOpaqueSceneOverlay = shader->IsOpaqueSceneOverlay(),
                            .CastsFaceShadow = shader->CastsFaceShadow(),
                            .ReceivesFaceShadow = shader->ReceivesFaceShadow(),
                        };
                        const auto properties = shader->GetProperties();
                        if (const auto& clock = shader->GetSceneTimeBinding(); clock && sceneSeconds != 0.0)
                        {
                            const float scale = clock->ScaleSlot ? surface->Values[*clock->ScaleSlot][0] : 1.0f;
                            auto& seconds = surface->Values[clock->TimeSlot][0];
                            constexpr double kMaxSeconds = std::numeric_limits<float>::max();
                            seconds = static_cast<float>(std::clamp(sceneSeconds * scale + seconds, -kMaxSeconds, kMaxSeconds));
                        }
                        if (previewSeconds != 0.0f)
                        {
                            for (std::size_t slot = 0; slot < properties.size(); ++slot)
                            {
                                if (properties[slot].UsesAnimationPreviewTime)
                                {
                                    surface->Values[slot][0] += previewSeconds;
                                }
                            }
                        }
                        if (shader->HasExplicitVertexOffsetProperties())
                        {
                            auto& offsets = surface->VertexOffsetValues.emplace();
                            for (std::size_t slot = 0; slot < properties.size(); ++slot)
                            {
                                if (properties[slot].AffectsVertexOffset)
                                {
                                    offsets.push_back(surface->Values[slot]);
                                }
                            }
                        }
                    }
                }
                if (LIBE_WITH_TOON_RENDERING && !isCameraOnly && surface && (surface->CastsFaceShadow || surface->ReceivesFaceShadow) &&
                    faceShadowGroup == 0 && nextFaceShadowGroup < kMaxFaceShadowGroup)
                {
                    faceShadowGroup = ++nextFaceShadowGroup;
                }
                if (dynamic && surface && surface->IsTranslucent)
                {
                    throw std::invalid_argument("Dynamic mesh sections require opaque materials.");
                }
                if (staticMesh && (!surface || !surface->IsTranslucent))
                {
                    receiverIndices.emplace_back(staticMesh, frame.Meshes.size());
                }
                frame.Meshes.push_back(StaticMeshInstance
                {
                    .Mesh = std::move(geometry),
                    .Transform = actor.GetTransform(),
                    .Surface = std::move(surface),
                    .IsSelected = &actor == outlinedActor,
                    .DeformationSource = std::move(deformationSource),
                    .Deformation = std::move(deformation),
                    .ToonOutlineGroup = outlineGroup,
                    .FaceShadowGroup = faceShadowGroup,
                    .WorldMatrix = worldMatrix,
                    .VisibleInViews = std::move(visibleInViews),
                    .IsCameraOnly = isCameraOnly,
                    .IsVisibleInRayTracing = !staticMesh || staticMesh->IsVisibleInRayTracing(),
                    .Dynamic = std::move(dynamic),
                });
            });
        });
        for (auto& [receiver, decal] : decals)
        {
            const auto found = std::ranges::find(receiverIndices, receiver, &decltype(receiverIndices)::value_type::first);
            if (found != receiverIndices.end())
            {
                decal.ReceiverIndex = found->second;
                frame.Decals.push_back(std::move(decal));
            }
        }
        return frame;
    }

#if !PLATFORM_ANDROID && !PLATFORM_IOS
    void Engine::Initialize(const WindowDesc& desc)
    {
        m_application.OpenWindow(desc);
        try
        {
            if (!m_scene)
            {
                m_scene = MakeShared<Scene>();
                m_simulationScene = m_scene;
            }

            m_renderer.Initialize(m_application.GetWindowSurface());
            m_renderThread = std::make_unique<RenderThread>();
            SetSimulationScene(m_scene);
            m_frameTimer.Reset();
            m_waitForEvents = false;
            m_isIdle = false;
        }
        catch (...)
        {
            Shutdown();
            throw;
        }
    }
#endif

    void Engine::InitializeOffscreen()
    {
        try
        {
            if (!m_scene)
            {
                m_scene = MakeShared<Scene>();
                m_simulationScene = m_scene;
            }

            m_renderer.InitializeOffscreen();
            SetSimulationScene(m_scene);
        }
        catch (...)
        {
            Shutdown();
            throw;
        }
    }

    std::vector<uint8_t> Engine::TickOffscreen(uint32_t width, uint32_t height, float deltaTime,
        std::span<const PlatformEvent> events, float dpiScale, OffscreenRenderPolicy policy)
    {
        if (!m_scene || !ApplyFrameInput(width, height, events, false, dpiScale))
        {
            throw std::logic_error("An offscreen frame requires a live scene.");
        }

        TickSimulation(deltaTime);
        if (!m_scene)
        {
            throw std::logic_error("The scene was destroyed during the offscreen frame.");
        }

        const auto frame = CaptureFrame(width, height, dpiScale, deltaTime, policy == OffscreenRenderPolicy::Always);
        if (!frame)
        {
            return {};
        }
        return m_renderer.RenderOffscreen(*frame);
    }

    std::optional<RenderFrameData> Engine::CaptureFrame(uint32_t width, uint32_t height, float dpiScale,
        float deltaTime, bool forceRedraw)
    {
        const auto scene = GetScene();
        std::optional<OverlayView> gameView;
        const auto views = GetFrameViews(*scene, width, height, deltaTime, gameView);
        if (!ShouldRender(forceRedraw))
        {
            return {};
        }
        m_frameDraws.clear();
        if (!m_overlay && m_gameViewport)
        {
            m_gameViewport->ArrangeViewport(SlateGeometry
            {
                .LocalSize =
                {
                    static_cast<float>(width) / dpiScale, static_cast<float>(height) / dpiScale,
                },
                .Scale = dpiScale,
                .ClipRect =
                {
                    0, 0, static_cast<float>(width), static_cast<float>(height),
                },
            });
            m_gameViewport->AppendViewportDraws(m_frameDraws);
        }
        const auto draws = m_overlay ? m_overlay->Paint() : std::span<const SlateColorRect>(m_frameDraws);
        const auto outlinedActor = m_overlay ? m_overlay->GetOutlinedActor() : nullptr;
        return CaptureRenderFrame(width, height, *scene, views, draws,
            outlinedActor.Get(), m_renderSettings, deltaTime);
    }

    void Engine::RequestRedraw() noexcept
    {
        if (m_overlay)
        {
            m_overlay->RequestRedraw();
        }
    }

    bool Engine::ShouldRender(bool force) const noexcept
    {
        return force || !m_overlay || m_overlay->GetFrameMode() != OverlayFrameMode::Idle;
    }

#if !PLATFORM_ANDROID && !PLATFORM_IOS
    bool Engine::Tick()
    {
        RhiFrameTimeline timeline;
        if (m_renderThread)
        {
            timeline.InputWaitStart = RhiFrameTimeline::Now();
            m_renderThread->WaitForInputCapacity();
            timeline.InputWaitEnd = RhiFrameTimeline::Now();
        }
        const bool waitForEvents = m_waitForEvents && !(m_overlay && m_overlay->HasAdditionalWindows());
        // Wake on native input. Bound the idle wait for background work, render failures
        // and floating windows with independent X11 connections.
        constexpr int kIdleWaitMs = 16;
        const bool isOpen = waitForEvents ? m_application.WaitForEvents() :
            m_isIdle ? m_application.WaitForEvents(kIdleWaitMs) : m_application.PollEvents();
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
        if (!ApplyFrameInput(surface.Width, surface.Height, events, true, surface.DpiScale))
        {
            return false;
        }

        if (waitForEvents)
        {
            m_frameTimer.Reset();
        }

        return TickWindow(surface, m_frameTimer.Advance(), m_application.ConsumeRedrawRequest(), timeline);
    }
#endif

    bool Engine::TickWindow(const WindowSurface& surface, float deltaTime, bool forceRedraw,
        RhiFrameTimeline timeline)
    {
        timeline.GameStart = RhiFrameTimeline::Now();
        TickSimulation(deltaTime);
        if (!m_scene)
        {
            return false;
        }

        const bool isSuspended = surface.Width == 0 || surface.Height == 0;
        if (isSuspended && !m_waitForEvents && m_renderThread)
        {
            m_renderThread->Detach(m_renderer);
        }

        const bool presentedAdditional = m_overlay && m_overlay->TickAdditionalWindows(deltaTime);
        m_waitForEvents = isSuspended;
        if (isSuspended)
        {
            m_isIdle = !presentedAdditional;
            return true;
        }

        auto frame = CaptureFrame(surface.Width, surface.Height, surface.DpiScale, deltaTime, forceRedraw);
        m_isIdle = !frame && !presentedAdditional;
        if (frame)
        {
            frame->Timeline = timeline;
            SubmitWindowFrame(m_renderer, std::move(*frame));
        }
        return true;
    }

    std::span<const OverlayView> Engine::GetFrameViews(Scene& scene, uint32_t width, uint32_t height, float deltaTime,
        std::optional<OverlayView>& gameView)
    {
        if (m_overlay)
        {
            return m_overlay->UpdateViews(m_inputState, deltaTime);
        }
        if (width == 0 || height == 0)
        {
            return {};
        }

        auto camera = m_gameCamera.Lock();
        const auto* owner = camera && camera->IsAttached() ? camera->GetOwner() : nullptr;
        if (!owner || owner->GetScene() != &scene || !owner->IsActiveInHierarchy())
        {
            camera.Reset();
            std::as_const(scene).ForEachActor([&](const Actor& actor)
            {
                if (!camera && actor.IsActiveInHierarchy())
                {
                    camera = actor.GetComponent<CameraComponent>();
                }
            });
            m_gameCamera = camera;
        }
        if (!camera)
        {
            return {};
        }

        const RhiViewport viewport
        {
            .Width = width,
            .Height = height,
        };
        gameView.emplace(OverlayView
        {
            .View = camera->CreateRenderView(viewport),
        });
        return std::span(&gameView.value(), 1);
    }

    void WindowRenderer::Initialize(const WindowSurface& surface)
    {
        m_renderContext.Initialize(surface);
        InitializeRenderers();
    }

    void WindowRenderer::InitializeOffscreen()
    {
        m_renderContext.InitializeOffscreen();
        InitializeRenderers();
    }

    const std::shared_ptr<RhiGpuProfiler>& WindowRenderer::GetGpuProfiler() const noexcept
    {
        return m_gpuProfiler;
    }

    const std::shared_ptr<RhiGpuProfiler>& Engine::GetGpuProfiler() const noexcept
    {
        return m_renderer.GetGpuProfiler();
    }

    bool WindowRenderer::SupportsRayTracing() const noexcept
    {
        const auto& device = m_renderContext.GetDevice();
        if (!device.IsInitialized())
        {
            return false;
        }
        const auto& info = device.GetInfo();
        return info.SupportsRayQuery || info.SupportsRayDispatch;
    }

    void WindowRenderer::InitializeRenderers()
    {
        m_gpuProfiler = std::make_shared<RhiGpuProfiler>();
        m_skyRenderer.Initialize(m_renderContext.GetDevice());
        m_slateRenderer.Initialize(m_renderContext.GetDevice());
    }

    void WindowRenderer::Render(const RenderFrameData& frame)
    {
        const std::array<float, 4> color
        {
            0, 0, 0, 1,
        };

        auto& target = m_renderContext.GetSwapchain();
        target.BeginFrame(frame.Width, frame.Height, color);
        try
        {
            RecordFrame(target, frame);
            target.Present();
        }
        catch (...)
        {
            target.CancelFrame();
            throw;
        }
    }

    std::vector<uint8_t> WindowRenderer::RenderOffscreen(const RenderFrameData& frame)
    {
        const std::array<float, 4> color
        {
            0, 0, 0, 1,
        };

        auto& target = m_renderContext.GetOffscreenTarget();
        target.BeginFrame(frame.Width, frame.Height, color);
        try
        {
            RecordFrame(target, frame);
            return target.ReadPixels();
        }
        catch (...)
        {
            target.CancelFrame();
            throw;
        }
    }

    bool Engine::ApplyFrameInput(uint32_t width, uint32_t height, std::span<const PlatformEvent> events, bool windowed, float dpiScale)
    {
        if (m_overlay)
        {
            m_overlay->Arrange(width, height, dpiScale);
        }

        m_inputState.BeginFrame();
        m_inputState.Apply(events);
        InputCapture capture = m_overlay ? m_overlay->HandleInput(events) : InputCapture();
#if !PLATFORM_ANDROID && !PLATFORM_IOS
        if (windowed && m_overlay)
        {
            m_application.SetMouseCursor(m_overlay->GetMouseCursor());
        }
        if (windowed)
        {
            m_application.SetTextInputArea(m_overlay ? m_overlay->GetTextInputArea() : std::nullopt);
        }
#else
        (void)windowed;
#endif
        if (m_inputHandler)
        {
            const auto applicationCapture = m_inputHandler(events, m_inputState);
            capture.Keyboard |= applicationCapture.Keyboard;
            capture.Mouse |= applicationCapture.Mouse;
        }

        std::vector<MouseMoveEvent> gameplayPresses;
        Key consumedKey = Key::Count;
        if (!m_overlay && m_gameViewport)
        {
            const bool applicationCapturesMouse = capture.Mouse;
            if (applicationCapturesMouse)
            {
                m_gameViewport->ClearGameplayMouseButtons();
            }
            m_gameViewport->ArrangeViewport(SlateGeometry
            {
                .LocalSize =
                {
                    static_cast<float>(width) / dpiScale, static_cast<float>(height) / dpiScale,
                },
                .Scale = dpiScale,
                .ClipRect =
                {
                    0, 0, static_cast<float>(width), static_cast<float>(height),
                },
            });
            for (const auto& event : events)
            {
                const auto* key = std::get_if<KeyEvent>(&event);
                const bool releasesMouseLook = key && key->KeyCode == Key::Escape && key->IsDown &&
                    m_gameViewport->GetMouseLookAnchor().has_value();
                if (m_gameViewport->RouteInput(event, applicationCapturesMouse))
                {
                    capture.Mouse |= std::holds_alternative<MouseButtonEvent>(event) ||
                        std::holds_alternative<MouseMoveEvent>(event) || std::holds_alternative<MouseDeltaEvent>(event) ||
                        std::holds_alternative<MouseWheelEvent>(event);
                    if (releasesMouseLook)
                    {
                        consumedKey = Key::Escape;
                    }
                    else
                    {
                        capture.Keyboard |= key || std::holds_alternative<TextInputEvent>(event);
                    }
                }
                else if (const auto* button = std::get_if<MouseButtonEvent>(&event); !applicationCapturesMouse &&
                    button && button->IsDown && button->Button == MouseButton::Left)
                {
                    gameplayPresses.push_back(m_gameViewport->GetMouseLookAnchor().value_or(MouseMoveEvent
                    {
                        .X = button->X,
                        .Y = button->Y,
                    }));
                }
            }
        }
        m_routedInput = m_inputRouter.Route(m_inputState, capture, consumedKey);
        if (!m_overlay && m_gameViewport)
        {
            m_gameViewport->SetGameplayKeyboard(m_routedInput.Keyboard);
        }
        if (!gameplayPresses.empty())
        {
            const auto scene = m_simulationScene.Lock();
            for (const auto& press : gameplayPresses)
            {
                if (!scene || press.X < 0 || press.Y < 0 ||
                    static_cast<uint32_t>(press.X) >= width || static_cast<uint32_t>(press.Y) >= height)
                {
                    continue;
                }

                std::optional<OverlayView> gameView;
                if (!GetFrameViews(*scene, width, height, 0.0f, gameView).empty())
                {
                    const auto ray = gameView->View.UnprojectPixel(static_cast<float>(press.X), static_cast<float>(press.Y));
                    scene->DispatchPointerPressed(ray.NearPoint, ray.FarPoint);
                }
            }
        }
#if !PLATFORM_ANDROID && !PLATFORM_IOS
        if (windowed)
        {
            const bool wantsMouseLook = m_overlay ? m_overlay->WantsMouseLook() :
                m_gameViewport && m_gameViewport->GetMouseLookAnchor().has_value();
            const auto capturePoint = m_overlay ? m_overlay->GetMouseLookCapturePoint() :
                (m_gameViewport ? m_gameViewport->GetMouseLookCapturePoint() : std::nullopt);
            m_application.SetMouseLook(width != 0 && height != 0 && wantsMouseLook, capturePoint);
        }
#endif
        return static_cast<bool>(m_scene);
    }

    void WindowRenderer::RecordFrame(RhiFrame& target, const RenderFrameData& frame)
    {
        std::optional<RhiRenderPreparation> preparation;
        if (PLATFORM_WINDOWS && m_gpuProfiler->IsEnabled())
        {
            preparation.emplace();
        }
        const detail::PreparationCapture capture(preparation ? &*preparation : nullptr);
        detail::PreparationTimer recording(&RhiRenderPreparation::RecordFrameMs);
        m_staticMeshRenderer.RemoveExpiredMeshes();

        if (!frame.Views.empty())
        {
            const auto& light = frame.Light;
            auto& device = m_renderContext.GetDevice();
            std::vector<StaticMeshView> meshViews;
            meshViews.reserve(frame.Views.size());
            std::vector<PostProcessView> postProcessViews;
            postProcessViews.reserve(frame.Views.size());
            for (const auto& overlayView : frame.Views)
            {
                const auto& view = overlayView.View;
                const auto slot = overlayView.ExposureSlot ? static_cast<uint32_t>(*overlayView.ExposureSlot)
                    : static_cast<uint32_t>(postProcessViews.size());
                postProcessViews.push_back(PostProcessView
                {
                    .Viewport = view.GetViewport(),
                    .View = view.GetViewMatrix(),
                    .Projection = view.GetProjectionMatrix(),
                    .ExposureSlot = slot,
                    .SnapExposure = overlayView.SnapExposure,
                });
                m_skyRenderer.Record(target, view.GetViewport(), view.GetViewMatrix(), view.GetProjectionMatrix(),
                    light.TowardLight, light.Radiance);
                if (overlayView.ShowsGroundGrid)
                {
                    m_groundGridRenderer.Record(device, target, view.GetViewport(), view.GetViewMatrix(),
                        view.GetProjectionMatrix(), view.GetPosition());
                }
                meshViews.push_back(StaticMeshView
                {
                    .Viewport = view.GetViewport(),
                    .WorldToClip = view.GetViewProjectionMatrix(),
                    .CameraPosition = view.GetPosition(),
                    .ShowsSelectionOutline = overlayView.ShowsSelectionOutline,
                    .DepthProjection = {-view.GetProjectionMatrix()[2][2], view.GetProjectionMatrix()[3][2],
                        -view.GetProjectionMatrix()[2][3]},
                });
            }

            m_staticMeshRenderer.Record(device, target, meshViews, frame.Meshes, light, frame.Settings, frame.Decals);
            m_postProcessRenderer.Record(device, target, frame.Width, frame.Height, postProcessViews, frame.Settings,
                frame.DeltaTime, light.TowardLight, light.Radiance);
        }
        else
        {
            m_postProcessRenderer.ResetExposure();
        }
        m_slateRenderer.Record(&target, frame.Width, frame.Height, frame.Draws);
        recording.Stop();
        target.SetGpuProfiler(m_gpuProfiler, frame.Timeline, preparation);
    }

#endif

    SharedPtr<Scene> Engine::GetScene() noexcept
    {
        return GetPresentedScene();
    }

    SharedPtr<const Scene> Engine::GetScene() const noexcept
    {
        return GetPresentedScene();
    }

    void Engine::SetSimulationScene(const SharedPtr<Scene>& scene)
    {
#if !LIBE_SERVER
        if (m_simulationScene.Lock() != scene || !m_gameViewport)
        {
            SharedPtr<GameViewport> next;
            if (scene)
            {
                next = MakeShared<GameViewport>();
            }
            m_gameViewport.Destroy();
            m_gameViewport = std::move(next);
            if (scene)
            {
                scene->SetGameViewport(m_gameViewport);
            }
        }
        m_frameTimer.Reset();
        RequestRedraw();
#endif
        m_simulationScene = scene;
    }

    SharedPtr<Scene> Engine::GetPresentedScene() const noexcept
    {
        if (auto scene = m_simulationScene.Lock())
        {
            return scene;
        }
        return m_scene;
    }

    void Engine::ReplaceScene(const SharedRef<Scene>& scene)
    {
        check(scene);
        auto previous = m_scene;
        m_scene = scene;
        if (previous != m_scene)
        {
            if (previous && m_simulationScene.Lock() == previous)
            {
                SetSimulationScene(m_scene);
            }
#if !LIBE_SERVER
            RequestRedraw();
#endif
            previous.Destroy();
        }
    }

#if !LIBE_SERVER
    void Engine::TickSimulation(float deltaTime)
    {
        if (m_gameViewport)
        {
            m_gameViewport->AdvanceGameplayInputFrame();
        }
        if (const auto scene = m_simulationScene.Lock())
        {
            try
            {
                scene->Tick(deltaTime);
            }
            catch (...)
            {
                if (!m_overlay || !m_overlay->HandleSimulationFailure(scene, std::current_exception()))
                {
                    throw;
                }
            }
        }
    }

    const PlatformApplication& Engine::GetApplication() const noexcept
    {
        return m_application;
    }

    void Engine::SetOverlay(std::unique_ptr<EngineOverlay> overlay) noexcept
    {
#if !PLATFORM_ANDROID && !PLATFORM_IOS
        m_application.SetMouseLook(false);
        m_application.SetMouseCursor(MouseCursor::Arrow);
#endif
        m_overlay = std::move(overlay);
        RequestRedraw();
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

    void Engine::ResetFrameTimer() noexcept
    {
        m_frameTimer.Reset();
    }

#endif

    void Engine::Shutdown() noexcept
    {
#if !LIBE_SERVER
        m_renderThread.reset();
        m_overlay.reset();
        m_gameViewport.Destroy();
        m_gameViewport.Reset();
        m_frameDraws.clear();
        m_gameCamera.Reset();
#endif
        m_simulationScene.Reset();
        m_scene.Destroy();
        m_scene.Reset();
#if !LIBE_SERVER
        m_renderer.Shutdown();
        m_application.CloseWindow();
        m_inputState = InputState();
        m_inputRouter = InputRouter();
        m_routedInput = RoutedInput();
        m_inputHandler = nullptr;
#endif
    }

#if !LIBE_SERVER
    const RenderSettings& Engine::GetRenderSettings() const noexcept
    {
        return m_renderSettings;
    }

    TransparencyMethod Engine::GetEffectiveTransparency() const noexcept
    {
        return ResolveTransparency(m_renderSettings.Transparency, m_renderer.SupportsRayTracing());
    }

    void Engine::SetRenderSettings(const RenderSettings& settings) noexcept
    {
        if (m_renderSettings != settings)
        {
            m_renderSettings = settings;
            RequestRedraw();
        }
    }

    void Engine::SubmitWindowFrame(WindowRenderer& renderer, RenderFrameData frame)
    {
        frame.Settings = m_renderSettings;
        if (m_renderThread)
        {
            m_renderThread->Submit(renderer, std::move(frame));
        }
        else
        {
            renderer.Render(frame);
        }
    }

    void Engine::DetachWindowRenderer(WindowRenderer& renderer) noexcept
    {
        if (m_renderThread)
        {
            m_renderThread->Detach(renderer);
        }
    }

    void WindowRenderer::Shutdown() noexcept
    {
        auto& target = m_renderContext.GetSwapchain();
        target.CancelFrame();
        m_renderContext.GetOffscreenTarget().CancelFrame();
        m_postProcessRenderer.Shutdown();
        m_staticMeshRenderer.Shutdown();
        m_slateRenderer.Shutdown();
        m_groundGridRenderer.Shutdown();
        m_skyRenderer.Shutdown();
        m_renderContext.Shutdown();
    }
#endif
}
