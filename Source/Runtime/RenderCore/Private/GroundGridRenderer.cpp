#include "GroundGridRenderer.h"
#include "RhiFrame.h"
#include "ViewRayConstants.h"
#include "GroundGridVertex.generated.h"
#include "GroundGridPixel.generated.h"

namespace libe
{
    void GroundGridRenderer::Record(RhiDevice& device, RhiFrame& target, const RhiViewport& viewport,
        const Matrix4x4f& view, const Matrix4x4f& projection, const Vector3f& position)
    {
        check(projection[2][3] != 0.0f);
        if (!m_pipeline)
        {
            auto pipeline = std::make_shared<RhiPipeline>();
            pipeline->Initialize(device, RhiPipelineDesc
            {
                .Vertices = {},
                .VertexShader = std::as_bytes(std::span(shaders::kGroundGridVertex)),
                .PixelShader = std::as_bytes(std::span(shaders::kGroundGridPixel)),
                .AlphaBlend = true,
                .WritesHdrSceneColor = true,
            });
            m_pipeline = std::move(pipeline);
        }

        auto constants = MakeViewRayConstants(viewport, view, projection);
        constants[12] = position[0];
        constants[13] = position[1];
        constants[14] = position[2];
        target.Draw(RhiDrawCommand
        {
            .Pipeline = m_pipeline,
            .Constants = constants,
            .ConstantCount = 16,
            .VertexCount = 3,
            .Viewport = viewport,
        });
    }

    void GroundGridRenderer::Shutdown() noexcept
    {
        m_pipeline.reset();
    }
}
