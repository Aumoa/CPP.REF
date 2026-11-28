#pragma once

#include "EngineOverlay.h"
#include "GroundGridRenderer.h"
#include "RenderContext.h"
#include "SkyRenderer.h"
#include "SlateRhiRenderer.h"
#include "StaticMeshRenderer.h"
#include <vector>

namespace libe
{
    class Scene;

    // Render resources for one native surface. Multiple surfaces can draw the same Scene.
    class WindowRenderer final
    {
    public:
        void Initialize(const WindowSurface& surface);
        void InitializeOffscreen();
        void Render(const WindowSurface& surface, Scene& scene, std::span<const OverlayView> views,
            std::span<const SlateColorRect> draws, LightingPreference lighting);
        std::vector<uint8_t> RenderOffscreen(uint32_t width, uint32_t height, Scene& scene,
            std::span<const OverlayView> views, std::span<const SlateColorRect> draws, LightingPreference lighting);
        LightingMethod GetLastLightingMethod() const noexcept;
        void Shutdown() noexcept;

    private:
        void InitializeRenderers();
        LightingMethod RecordFrame(RhiFrame& target, uint32_t width, uint32_t height, Scene& scene,
            std::span<const OverlayView> views, std::span<const SlateColorRect> draws, LightingPreference lighting);

        RenderContext m_renderContext;
        SkyRenderer m_skyRenderer;
        GroundGridRenderer m_groundGridRenderer;
        StaticMeshRenderer m_staticMeshRenderer;
        SlateRhiRenderer m_slateRenderer;
        LightingMethod m_lastLightingMethod = LightingMethod::None;
    };
}
