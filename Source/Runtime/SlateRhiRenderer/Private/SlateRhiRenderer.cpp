#include "SlateRhiRenderer.h"
#include "RhiFrame.h"
#include "RhiTexture.h"
#include "GlyphOutline.h"
#include "GlyphCurveData.h"
#include "SlateImageVertex.generated.h"
#include "SlateImagePixel.generated.h"
#include "SlateGlyphVertex.generated.h"
#include "SlateGlyphPixel.generated.h"
#include "SlateColorVertex.generated.h"
#include "SlateColorPixel.generated.h"
#include <algorithm>
#include <cmath>
#include <vector>
#include <stdexcept>
#include <utility>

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
            .VertexShader = std::as_bytes(std::span(shaders::kSlateColorVertex)),
            .PixelShader = std::as_bytes(std::span(shaders::kSlateColorPixel)),
            .AlphaBlend = true,
        };
        auto pipeline = std::make_shared<RhiPipeline>();
        pipeline->Initialize(device, desc);
        auto imagePipeline = std::make_shared<RhiPipeline>();
        imagePipeline->Initialize(device, RhiPipelineDesc
        {
            .Vertices = std::span<const RhiVertex>(),
            .VertexShader = std::as_bytes(std::span(shaders::kSlateImageVertex)),
            .PixelShader = std::as_bytes(std::span(shaders::kSlateImagePixel)),
            .AlphaBlend = true,
            .SamplesTexture = true,
        });
        auto glyphPipeline = std::make_shared<RhiPipeline>();
        glyphPipeline->Initialize(device, RhiPipelineDesc
        {
            .Vertices = std::span<const RhiVertex>(),
            .VertexShader = std::as_bytes(std::span(shaders::kSlateGlyphVertex)),
            .PixelShader = std::as_bytes(std::span(shaders::kSlateGlyphPixel)),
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

    void SlateRhiRenderer::Record(RhiFrame* target, uint32_t width, uint32_t height,
        std::span<const SlateColorRect> rectangles)
    {
        if (target == nullptr || !m_pipeline)
        {
            throw std::logic_error("Slate rendering requires a target and an initialized renderer.");
        }

        const auto draws = Prepare(width, height, rectangles);
        for (const auto& prepared : draws)
        {
            const auto* glyph = prepared.Outline ? &GetGlyphData(prepared.Outline) : nullptr;
            RhiDrawCommand draw
            {
                .Pipeline = prepared.Outline ? m_glyphPipeline : (prepared.Texture ? m_imagePipeline : m_pipeline),
                .Constants =
                {
                },
                .ConstantCount = prepared.Outline ? 16u : 12u,
                .VertexCount = 6,
                .Viewport =
                {
                    .Width = width,
                    .Height = height,
                },
                .Texture = glyph ? glyph->Texture : prepared.Texture,
                .ColorPass = RhiColorPass::Slate,
            };
            std::copy(prepared.Constants.begin(), prepared.Constants.end(), draw.Constants.begin());
            draw.Constants[12] = glyph ? static_cast<float>(glyph->Offset) : 0.0f;
            target->Draw(draw);
        }
    }

    void SlateRhiRenderer::ClearGlyphCache() noexcept
    {
        m_glyphs.clear();
        m_glyphPages.clear();
    }

    const SlateRhiRenderer::GlyphData& SlateRhiRenderer::GetGlyphData(const std::shared_ptr<const GlyphOutline>& outline)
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
        // Normalize and validate once per unique curve, before duplicating band references.
        std::vector<GlyphCurveData> curves;
        curves.reserve(outline->Curves.size());
        for (const auto& curve : outline->Curves)
        {
            curves.push_back(PrepareGlyphCurve(curve));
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
            const float sampleY = outline->Bounds[1] + height * (static_cast<float>(band) + 0.5f) /
                static_cast<float>(GlyphOutline::kBandCount);
            std::vector<std::pair<float, uint32_t>> sorted;
            sorted.reserve(outline->Bands[band].size());
            for (const auto index : outline->Bands[band])
            {
                if (index >= curves.size())
                {
                    throw std::invalid_argument("Invalid glyph band curve index.");
                }
                const auto& curve = curves[index];
                const float u = std::clamp((sampleY - curve.Range[0]) * curve.Range[2], 0.0f, 1.0f);
                const float k = curve.Polynomial[3];
                const float denominator = k + std::sqrt(std::max(0.0f, k * k + (1.0f - 2.0f * k) * u));
                const float t = std::clamp(u / std::max(denominator, 1e-20f), 0.0f, 1.0f);
                const float x = (curve.Polynomial[0] * t + curve.Polynomial[1]) * t + curve.Polynomial[2];
                sorted.emplace_back(x, index);
            }
            std::ranges::sort(sorted);
            for (const auto& entry : sorted)
            {
                const auto index = entry.second;
                if (data.size() >= 1048576)
                {
                    throw std::invalid_argument("Invalid or oversized glyph acceleration data.");
                }
                const auto& curve = curves[index];
                data.push_back(curve.Polynomial);
                data.push_back(curve.Range);
            }
        }
        // Append immutable curve records to shared numeric pages. Repeated glyphs
        // bind the same texture; no coverage bitmap or size-dependent atlas is stored.
        constexpr uint32_t kDataWidth = 512;
        constexpr uint32_t kPageRows = 128;
        const auto rows = static_cast<uint32_t>((data.size() + kDataWidth - 1) / kDataWidth);
        data.resize(static_cast<std::size_t>(kDataWidth) * rows);
        static_assert(sizeof(Texel) == 16);
        if (m_glyphPages.empty() || rows > m_glyphPages.back().Height - m_glyphPages.back().UsedRows)
        {
            const auto heightRows = std::max(kPageRows, rows);
            auto texture = std::make_shared<RhiTexture>();
            std::vector<Texel> initial(static_cast<std::size_t>(kDataWidth) * heightRows);
            std::ranges::copy(data, initial.begin());
            texture->Initialize(*m_device, RhiTextureDesc
            {
                .Width = kDataWidth,
                .Height = heightRows,
                .Pixels = std::as_bytes(std::span(initial)),
                .Format = RhiTextureFormat::Rgba32Float,
            });
            m_glyphPages.push_back(GlyphPage
            {
                .Texture = std::move(texture),
                .Height = heightRows,
                .UsedRows = rows,
            });
            return m_glyphs.emplace(outline, GlyphData
            {
                .Texture = m_glyphPages.back().Texture,
                .Offset = 0,
            }).first->second;
        }
        auto& page = m_glyphPages.back();
        const auto offset = page.UsedRows * kDataWidth;
        page.Texture->Update(RhiTextureRegion
        {
            .Y = page.UsedRows,
            .Width = kDataWidth,
            .Height = rows,
            .Pixels = std::as_bytes(std::span(data)),
        });
        page.UsedRows += rows;
        return m_glyphs.emplace(outline, GlyphData
        {
            .Texture = page.Texture,
            .Offset = offset,
        }).first->second;
    }

}
