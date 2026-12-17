#pragma once

#include "EngineOverlay.h"
#include "GroundGridRenderer.h"
#include "PostProcessRenderer.h"
#include "RenderContext.h"
#include "RhiGpuProfiler.h"
#include "SkyRenderer.h"
#include "SlateRhiRenderer.h"
#include "StaticMeshRenderer.h"
#include <vector>

namespace libe
{
    class Scene;

    struct RenderFrameData
    {
        uint32_t Width;
        uint32_t Height;
        std::vector<OverlayView> Views;
        std::vector<SlateColorRect> Draws;
        std::vector<StaticMeshInstance> Meshes;
        DirectionalLight Light;
        RenderSettings Settings;
        float DeltaTime = 0.0f;
        std::vector<ProjectedDecal> Decals = {};
        RhiFrameTimeline Timeline = {};
    };

    // Capture on the scene and widget owner thread. Views and draw lists are copied.
    // Sampled GPU textures are retained and their contents are owned by the rendering path.
    RenderFrameData CaptureRenderFrame(uint32_t width, uint32_t height, const Scene& scene,
        std::span<const OverlayView> views, std::span<const SlateColorRect> draws,
        const Actor* outlinedActor = nullptr, const RenderSettings& settings = RenderSettings(), float deltaTime = 0.0f);

    // Render resources for one native surface.
    class WindowRenderer final
    {
    public:
        void Initialize(const WindowSurface& surface);
        void InitializeOffscreen();
        void Render(const RenderFrameData& frame);
        std::vector<uint8_t> RenderOffscreen(const RenderFrameData& frame);
        void Shutdown() noexcept;
        const std::shared_ptr<RhiGpuProfiler>& GetGpuProfiler() const noexcept;
        bool SupportsRayTracing() const noexcept;

    private:
        friend class MobileGraphics;
        void InitializeRenderers();
        void RecordFrame(RhiFrame& target, const RenderFrameData& frame);

        std::shared_ptr<RhiGpuProfiler> m_gpuProfiler;
        RenderContext m_renderContext;
        SkyRenderer m_skyRenderer;
        GroundGridRenderer m_groundGridRenderer;
        StaticMeshRenderer m_staticMeshRenderer;
        SlateRhiRenderer m_slateRenderer;
        PostProcessRenderer m_postProcessRenderer;
    };
}
