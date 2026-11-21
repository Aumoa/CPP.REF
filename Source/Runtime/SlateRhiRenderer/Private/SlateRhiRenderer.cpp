#include "SlateRhiRenderer.h"
#include "RhiSwapchain.h"
#include "RhiTexture.h"
#include "GlyphOutline.h"
#if defined(__APPLE__)
#include "SlateColorLibrary.h"
#include "SlateImageLibrary.h"
#include "SlateGlyphLibrary.h"
#else
#include "SlateGlyphVertex.h"
#include "SlateGlyphPixel.h"
#include "SlateColorVertex.h"
#include "SlateColorPixel.h"
#include "SlateImageVertex.h"
#include "SlateImagePixel.h"
#endif
#include <algorithm>
#include <cmath>
#include <vector>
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
        auto glyphPipeline = std::make_shared<RhiPipeline>();
        glyphPipeline->Initialize(device, RhiPipelineDesc
        {
            .Vertices = std::span<const RhiVertex>(),
#if defined(__APPLE__)
            .VertexShader = std::as_bytes(std::span(shaders::kSlateGlyphLibrary)),
            .PixelShader = std::as_bytes(std::span(shaders::kSlateGlyphLibrary)),
#else
            .VertexShader = std::as_bytes(std::span(shaders::kSlateGlyphVertex)),
            .PixelShader = std::as_bytes(std::span(shaders::kSlateGlyphPixel)),
#endif
            .AlphaBlend = true,
            .SamplesTexture = true,
        });
        m_device = &device;
        m_glyphPipeline = std::move(glyphPipeline);
        m_pipeline = std::move(pipeline);
        m_imagePipeline = std::move(imagePipeline);
    }

    void SlateRhiRenderer::Shutdown() noexcept
    {
        ClearGlyphCache();
        m_glyphPipeline.reset();
        m_pipeline.reset();
        m_imagePipeline.reset();
        m_device = nullptr;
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
                .Pipeline = prepared.Outline ? m_glyphPipeline : (prepared.Texture ? m_imagePipeline : m_pipeline),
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
                .Texture = prepared.Outline ? GetGlyphTexture(prepared.Outline) : prepared.Texture,
            };
            std::copy(prepared.Constants.begin(), prepared.Constants.end(), draw.Constants.begin());
            target->Draw(draw);
        }
    }

    void SlateRhiRenderer::ClearGlyphCache() noexcept
    {
        m_glyphs.clear();
    }

    std::shared_ptr<RhiTexture> SlateRhiRenderer::GetGlyphTexture(const std::shared_ptr<const GlyphOutline>& outline)
    {
        if (const auto found = m_glyphs.find(outline); found != m_glyphs.end())
        {
            return found->second;
        }
        if (outline->Curves.empty() || outline->Curves.size() > 32768)
        {
            throw std::invalid_argument("Invalid glyph curve count.");
        }
        for (const float bound : outline->Bounds)
        {
            if (!std::isfinite(bound))
            {
                throw std::invalid_argument("Glyph bounds must be finite.");
            }
        }
        const float height = outline->Bounds[3] - outline->Bounds[1];
        if (height <= 0)
        {
            throw std::invalid_argument("A drawable glyph must have positive height.");
        }
        for (const auto& curve : outline->Curves)
        {
            for (const auto& point : { curve.Start, curve.Control, curve.End })
            {
                if (!std::isfinite(point[0]) || !std::isfinite(point[1]))
                {
                    throw std::invalid_argument("Glyph curves must be finite.");
                }
            }
        }

        using Texel = std::array<float, 4>;
        std::vector<Texel> data(1 + GlyphOutline::kBandCount);
        data[0] = Texel
        {
            outline->Bounds[1], height, static_cast<float>(GlyphOutline::kBandCount), outline->EvenOddFill ? 1.0f : 0.0f,
        };
        for (uint32_t band = 0; band < GlyphOutline::kBandCount; ++band)
        {
            data[1 + band] = Texel
            {
                static_cast<float>(data.size()), static_cast<float>(outline->Bands[band].size()), 0, 0,
            };
            for (const auto index : outline->Bands[band])
            {
                if (index >= outline->Curves.size() || data.size() >= 1048576)
                {
                    throw std::invalid_argument("Invalid or oversized glyph acceleration data.");
                }
                const auto& curve = outline->Curves[index];
                data.push_back(Texel
                {
                    curve.Start[0], curve.Start[1], curve.Control[0], curve.Control[1],
                });
                data.push_back(Texel
                {
                    curve.End[0], curve.End[1], 0, 0,
                });
            }
        }
        constexpr uint32_t kDataWidth = 64;
        const auto rows = static_cast<uint32_t>((data.size() + kDataWidth - 1) / kDataWidth);
        data.resize(static_cast<size_t>(kDataWidth) * rows);
        static_assert(sizeof(Texel) == 16);
        auto texture = std::make_shared<RhiTexture>();
        texture->Initialize(*m_device, RhiTextureDesc
        {
            .Width = kDataWidth,
            .Height = rows,
            .Pixels = std::as_bytes(std::span(data)),
            .Format = RhiTextureFormat::Rgba32Float,
        });
        m_glyphs.emplace(outline, texture);
        return texture;
    }

}
