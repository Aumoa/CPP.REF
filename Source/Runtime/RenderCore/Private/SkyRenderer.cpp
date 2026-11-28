#include "SkyRenderer.h"
#include "PlatformDefines.h"
#include "RhiSwapchain.h"
#include "ViewRayConstants.h"
#if PLATFORM_MACOS
#include "SkyLibrary.h"
#else
#include "SkyVertex.h"
#include "SkyPixel.h"
#endif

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
        target.Draw(RhiDrawCommand
        {
            .Pipeline = m_pipeline,
            .Constants = MakeViewRayConstants(viewport, view, projection),
            .ConstantCount = 12,
            .VertexCount = 3,
            .Viewport = viewport,
        });
    }
}
