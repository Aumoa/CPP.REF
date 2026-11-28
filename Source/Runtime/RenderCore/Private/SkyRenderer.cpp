#include "SkyRenderer.h"
#include "PlatformDefines.h"
#include "RhiFrame.h"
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

    void SkyRenderer::Record(RhiFrame& target, const RhiViewport& viewport, const Matrix4x4f& view,
        const Matrix4x4f& projection, const Vector3f& towardSun, const Vector3f& sunRadiance) const
    {
        auto constants = MakeViewRayConstants(viewport, view, projection);
        for (std::size_t axis = 0; axis < 3; ++axis)
        {
            constants[12 + axis] = towardSun[axis];
            constants[16 + axis] = sunRadiance[axis];
        }
        target.Draw(RhiDrawCommand
        {
            .Pipeline = m_pipeline,
            .Constants = constants,
            .ConstantCount = 20,
            .VertexCount = 3,
            .Viewport = viewport,
        });
    }
}
