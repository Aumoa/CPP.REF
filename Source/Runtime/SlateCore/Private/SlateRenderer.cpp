#include "SlateRenderer.h"
#include "SlateColorVertex.h"
#include "SlateColorPixel.h"
#include <algorithm>
#include <stdexcept>

namespace libe
{
    void SlateRenderer::Initialize(RhiSwapchain& target)
    {
        const RhiPipelineDesc desc
        {
            .Vertices = std::span<const RhiVertex>(),
            .VertexShader = std::as_bytes(std::span(shaders::kSlateColorVertex)),
            .PixelShader = std::as_bytes(std::span(shaders::kSlateColorPixel)),
            .AlphaBlend = true,
        };
        if (m_pipeline.Owner != nullptr)
        {
            throw std::logic_error("Renderer is already initialized.");
        }
        m_pipeline = target.CreatePipeline(desc);
    }

    void SlateRenderer::Shutdown(RhiSwapchain& target) noexcept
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

    void SlateRenderer::Record(RhiSwapchain& target, uint32_t width, uint32_t height,
        std::span<const SlateColorRect> rectangles) const
    {
        if (width == 0 || height == 0)
        {
            return;
        }
        for (const auto& rect : rectangles)
        {
            if (rect.X >= width || rect.Y >= height || rect.Width == 0 || rect.Height == 0)
            {
                continue;
            }
            const auto right = rect.X + std::min(rect.Width, width - rect.X);
            const auto bottom = rect.Y + std::min(rect.Height, height - rect.Y);
            RhiDrawCommand draw
            {
                .Pipeline = m_pipeline,
                .Constants =
                {
                    2.0f * static_cast<float>(rect.X) / static_cast<float>(width) - 1.0f,
                    1.0f - 2.0f * static_cast<float>(rect.Y) / static_cast<float>(height),
                    2.0f * static_cast<float>(right) / static_cast<float>(width) - 1.0f,
                    1.0f - 2.0f * static_cast<float>(bottom) / static_cast<float>(height),
                    rect.Color[0], rect.Color[1], rect.Color[2], rect.Color[3],
                },
                .ConstantCount = 8,
                .VertexCount = 6,
                .Viewport =
                {
                    .Width = width,
                    .Height = height,
                },
            };
            target.Draw(draw);
        }
    }
}
