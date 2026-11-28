#pragma once

#include "EngineOverlay.h"
#include "GroundGridRenderer.h"
#include "RenderContext.h"
#include "SkyRenderer.h"
#include "SlateRhiRenderer.h"
#include "StaticMeshRenderer.h"

namespace libe
{
    class Scene;

    // Render resources for one native surface. Multiple surfaces can draw the same Scene.
    class WindowRenderer final
    {
    public:
        void Initialize(const WindowSurface& surface);
        void Render(const WindowSurface& surface, Scene& scene, std::span<const OverlayView> views,
            std::span<const SlateColorRect> draws);
        void Shutdown() noexcept;

    private:
        RenderContext m_renderContext;
        SkyRenderer m_skyRenderer;
        GroundGridRenderer m_groundGridRenderer;
        StaticMeshRenderer m_staticMeshRenderer;
        SlateRhiRenderer m_slateRenderer;
    };
}
