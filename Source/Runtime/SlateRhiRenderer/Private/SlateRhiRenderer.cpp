#include "SlateRhiRenderer.h"
#include "RhiSwapchain.h"
#if defined(__APPLE__)
#include "SlateColorLibrary.h"
#include "SlateImageLibrary.h"
#else
#include "SlateColorVertex.h"
#include "SlateColorPixel.h"
#include "SlateImageVertex.h"
#include "SlateImagePixel.h"
#endif
#include <algorithm>
#include <stdexcept>

namespace libe
{
    void SlateRhiRenderer::Initialize(RhiDevice& device)
    {
        if (m_pipeline)
        {
            throw std::logic_error("Renderer is already initialized.");
        }

        const RhiPipelineDesc desc
        {
            .Vertices = std::span<const RhiVertex>(),
#if defined(__APPLE__)
            .VertexShader = std::as_bytes(std::span(shaders::kSlateColorLibrary)),
            .PixelShader = std::as_bytes(std::span(shaders::kSlateColorLibrary)),
#else
            .VertexShader = std::as_bytes(std::span(shaders::kSlateColorVertex)),
            .PixelShader = std::as_bytes(std::span(shaders::kSlateColorPixel)),
#endif
            .AlphaBlend = true,
        };
        auto pipeline = std::make_shared<RhiPipeline>();
        pipeline->Initialize(device, desc);
        auto imagePipeline = std::make_shared<RhiPipeline>();
        imagePipeline->Initialize(device, RhiPipelineDesc
        {
            .Vertices = std::span<const RhiVertex>(),
#if defined(__APPLE__)
            .VertexShader = std::as_bytes(std::span(shaders::kSlateImageLibrary)),
            .PixelShader = std::as_bytes(std::span(shaders::kSlateImageLibrary)),
#else
            .VertexShader = std::as_bytes(std::span(shaders::kSlateImageVertex)),
            .PixelShader = std::as_bytes(std::span(shaders::kSlateImagePixel)),
#endif
            .AlphaBlend = true,
            .SamplesTexture = true,
        });
        m_pipeline = std::move(pipeline);
        m_imagePipeline = std::move(imagePipeline);
    }

    void SlateRhiRenderer::Shutdown() noexcept
    {
        m_pipeline.reset();
        m_imagePipeline.reset();
    }

    void SlateRhiRenderer::Record(RhiSwapchain* target, uint32_t width, uint32_t height,
        std::span<const SlateColorRect> rectangles)
    {
        if (target == nullptr || !m_pipeline)
        {
            throw std::logic_error("Slate rendering requires a target and an initialized renderer.");
        }

        const auto draws = Prepare(width, height, rectangles);
        for (const auto& prepared : draws)
        {
            RhiDrawCommand draw
            {
                .Pipeline = prepared.Texture ? m_imagePipeline : m_pipeline,
                .Constants =
                {
                },
                .ConstantCount = 12,
                .VertexCount = 6,
                .Viewport =
                {
                    .Width = width,
                    .Height = height,
                },
                .Texture = prepared.Texture,
            };
            std::copy(prepared.Constants.begin(), prepared.Constants.end(), draw.Constants.begin());
            target->Draw(draw);
        }
    }
}
