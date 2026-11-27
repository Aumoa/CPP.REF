#include "PlatformDefines.h"
#include "SimpleRenderer.h"
#if PLATFORM_MACOS
#include "TriangleLibrary.h"
#else
#include "TriangleVertex.h"
#include "TrianglePixel.h"
#endif
#include <stdexcept>

namespace libe
{
    void SimpleRenderer::Initialize(RhiDevice& device, std::span<const RhiVertex> vertices)
    {
        if (vertices.size() != 3)
        {
            throw std::invalid_argument("The diagnostic renderer requires three vertices.");
        }
        const RhiPipelineDesc desc
        {
            .Vertices = vertices,
#if PLATFORM_MACOS
            .VertexShader = std::as_bytes(std::span(shaders::kTriangleLibrary)),
            .PixelShader = std::as_bytes(std::span(shaders::kTriangleLibrary)),
#else
            .VertexShader = std::as_bytes(std::span(shaders::kTriangleVertex)),
            .PixelShader = std::as_bytes(std::span(shaders::kTrianglePixel)),
#endif
        };
        if (m_pipeline)
        {
            throw std::logic_error("Renderer is already initialized.");
        }
        auto pipeline = std::make_shared<RhiPipeline>();
        pipeline->Initialize(device, desc);
        m_pipeline = std::move(pipeline);
    }

    void SimpleRenderer::Shutdown() noexcept
    {
        m_pipeline.reset();
    }

    void SimpleRenderer::Record(RhiSwapchain& target, const RenderTriangle& triangle) const
    {
        const auto matrix = triangle.LocalToWorld * triangle.ViewProjection;
        RhiDrawCommand draw
        {
            .Pipeline = m_pipeline,
            .Constants =
            {
            },
            .ConstantCount = 16,
            .VertexCount = 3,
            .Viewport = triangle.Viewport,
        };
        for (std::size_t row = 0; row < 4; ++row)
        {
            for (std::size_t column = 0; column < 4; ++column)
            {
                draw.Constants[row * 4 + column] = matrix[row][column];
            }
        }
        target.Draw(draw);
    }
}
