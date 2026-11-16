#pragma once

#include "Matrix.h"
#include "RhiDevice.h"
#include "RhiSwapchain.h"
#include <array>
#include <optional>
#include <span>

namespace libe
{
    // Values copied from the engine scene for one synchronous presentation.
    struct RenderTriangle
    {
        Matrix4x4F LocalToWorld;
        Matrix4x4F ViewProjection;
        RhiViewport Viewport;
    };

    struct RenderFrame
    {
        uint32_t Width;
        uint32_t Height;
        std::array<float, 4> ClearColor;
        std::optional<RenderTriangle> Triangle;
    };

    // The window must outlive the renderer. Calls are restricted to its owning thread.
    class Renderer final
    {
    public:
        void Initialize(const WindowSurface& surface, std::span<const RhiVertex> vertices);
        void Render(const RenderFrame& frame);
        void Shutdown() noexcept;

    private:
        RhiDevice m_device;
        RhiSwapchain m_swapchain;
    };
}
