#include "SimpleRenderer.h"
#include "TriangleVertex.h"
#include "TrianglePixel.h"
#include <stdexcept>

namespace libe
{
    void SimpleRenderer::Initialize(RhiSwapchain& target, std::span<const RhiVertex> vertices)
    {
        if (vertices.size() != 3)
        {
            throw std::invalid_argument("The diagnostic renderer requires three vertices.");
        }
        const RhiPipelineDesc desc
        {
            .Vertices = vertices,
            .VertexShader = std::as_bytes(std::span(shaders::kTriangleVertex)),
            .PixelShader = std::as_bytes(std::span(shaders::kTrianglePixel)),
        };
        if (m_pipeline.Owner != nullptr)
        {
            throw std::logic_error("Renderer is already initialized.");
        }
        m_pipeline = target.CreatePipeline(desc);
    }

    void SimpleRenderer::Shutdown(RhiSwapchain& target) noexcept
    {
        if (m_pipeline.Owner != nullptr)
        {
            try
            {
                target.DestroyPipeline(m_pipeline);
            }
            catch (...)
            {
                // The swapchain retains any resource that could not be safely released.
            }
            m_pipeline = RhiPipelineId();
        }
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
