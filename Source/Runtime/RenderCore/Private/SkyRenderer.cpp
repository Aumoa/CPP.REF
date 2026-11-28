#include "SkyRenderer.h"
#include "PlatformDefines.h"
#include "RhiSwapchain.h"
#if PLATFORM_MACOS
#include "SkyLibrary.h"
#else
#include "SkyVertex.h"
#include "SkyPixel.h"
#endif
#include <cmath>
#include <numbers>

namespace libe
{
    void SkyRenderer::Initialize(RhiDevice& device)
    {
        check(!m_pipeline);
        auto pipeline = std::make_shared<RhiPipeline>();
        pipeline->Initialize(device, RhiPipelineDesc
        {
            .Vertices = {},
#if PLATFORM_MACOS
            .VertexShader = std::as_bytes(std::span(shaders::kSkyLibrary)),
            .PixelShader = std::as_bytes(std::span(shaders::kSkyLibrary)),
#else
            .VertexShader = std::as_bytes(std::span(shaders::kSkyVertex)),
            .PixelShader = std::as_bytes(std::span(shaders::kSkyPixel)),
#endif
        });
        m_pipeline = std::move(pipeline);
    }

    void SkyRenderer::Shutdown() noexcept
    {
        m_pipeline.reset();
    }

    void SkyRenderer::Record(RhiSwapchain& target, const RhiViewport& viewport, const Matrix4x4f& view,
        const Matrix4x4f& projection) const
    {
        // An orthographic camera still draws a directional sky with a 60-degree vertical field of view.
        const auto perspective = projection[2][3] != 0.0f;
        const auto up = perspective ? 1.0f / projection[1][1] : std::tan(std::numbers::pi_v<float> / 6.0f);
        const auto right = perspective ? 1.0f / projection[0][0] : up * viewport.Width / viewport.Height;
        target.Draw(RhiDrawCommand
        {
            .Pipeline = m_pipeline,
            .Constants =
            {
                view[0][0] * right, view[1][0] * right, view[2][0] * right, 0.0f,
                view[0][1] * up, view[1][1] * up, view[2][1] * up, 0.0f,
                -view[0][2], -view[1][2], -view[2][2], 0.0f,
            },
            .ConstantCount = 12,
            .VertexCount = 3,
            .Viewport = viewport,
        });
    }
}
