#include "SlateRhiRenderer.h"
#include "RhiFrame.h"
#include "RhiTexture.h"
#include "GlyphOutline.h"
#include "GlyphCurveData.h"
#include "SlateImageVertex.generated.h"
#include "SlateImagePixel.generated.h"
#include "SlateGlyphVertex.generated.h"
#include "SlateGlyphPixel.generated.h"
#include "SlateGlyphCoverage.generated.h"
#include "SlateCoveragePixel.generated.h"
#include "SlateColorVertex.generated.h"
#include "SlateColorPixel.generated.h"
#include <algorithm>
#include <cmath>
#include <memory_resource>
#include <vector>
#include <stdexcept>
#include <utility>

namespace libe
{
    namespace
    {
        struct CoverageKey
        {
            const GlyphOutline* Outline;
            std::array<float, 4> Source;
            uint32_t Width;
            uint32_t Height;
            bool operator==(const CoverageKey&) const = default;
        };

        struct CoverageHash
        {
            std::size_t operator()(const CoverageKey& key) const noexcept
            {
                auto hash = std::hash<const void*>()(key.Outline);
                const auto combine = [&](std::size_t value)
                {
                    hash ^= value + 0x9e3779b9 + (hash << 6) + (hash >> 2);
                };
                combine(key.Width);
                combine(key.Height);
                for (const auto value : key.Source)
                {
                    combine(std::hash<float>()(value));
                }
                return hash;
            }
        };
    }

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
        auto coveragePipeline = std::make_shared<RhiPipeline>();
        coveragePipeline->Initialize(device, RhiPipelineDesc
        {
            .VertexShader = std::as_bytes(std::span(shaders::kSlateGlyphVertex)),
            .PixelShader = std::as_bytes(std::span(shaders::kSlateGlyphCoverage)),
            .SamplesTexture = true,
            .WritesTexture = true,
            .PixelEntryPoint = "CoverageMain",
        });
        auto coverageImagePipeline = std::make_shared<RhiPipeline>();
        coverageImagePipeline->Initialize(device, RhiPipelineDesc
        {
            .VertexShader = std::as_bytes(std::span(shaders::kSlateImageVertex)),
            .PixelShader = std::as_bytes(std::span(shaders::kSlateCoveragePixel)),
            .AlphaBlend = true,
            .SamplesTexture = true,
            .PixelEntryPoint = "CoverageMain",
        });
        m_coverageImagePipeline = std::move(coverageImagePipeline);
        m_coveragePipeline = std::move(coveragePipeline);
        m_device = &device;
        m_glyphPipeline = std::move(glyphPipeline);
        m_pipeline = std::move(pipeline);
        m_imagePipeline = std::move(imagePipeline);
    }

    void SlateRhiRenderer::Shutdown() noexcept
    {
        ClearGlyphCache();
        m_coverageImagePipeline.reset();
        m_coveragePipeline.reset();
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
        if (draws.empty())
        {
            return;
        }
        struct Entry
        {
            CoverageKey Key;
            std::size_t FirstDraw;
            uint32_t Count = 1;
            uint32_t X = 0;
            uint32_t Y = 0;
            bool Cached = false;
        };
        // Reuse backing storage, not cache contents. Monotonic allocation avoids
        // a separate heap allocation for every phase key on each frame.
        const auto scratchBytes = draws.size() * (sizeof(Entry) + sizeof(CoverageKey) + 96);
        if (m_frameScratch.size() < scratchBytes)
        {
            m_frameScratch.resize(scratchBytes);
        }
        std::pmr::monotonic_buffer_resource scratch(m_frameScratch.data(), m_frameScratch.size());
        std::pmr::vector<Entry> entries(&scratch);
        entries.reserve(draws.size());
        std::pmr::unordered_map<CoverageKey, std::size_t, CoverageHash> lookup(&scratch);
        lookup.reserve(draws.size());
        std::pmr::vector<std::size_t> entryIndices(draws.size(), SIZE_MAX, &scratch);
        for (std::size_t i = 0; i < draws.size(); ++i)
        {
            const auto& prepared = draws[i];
            if (!prepared.Outline)
            {
                continue;
            }
            const auto& c = prepared.Constants;
            // Prepared bounds are clipped integer pixel edges. Source coordinates include
            // the exact subpixel phase; different phases must not share raster coverage.
            const auto left = std::lround((c[0] + 1.0f) * 0.5f * width);
            const auto top = std::lround((1.0f - c[1]) * 0.5f * height);
            const auto right = std::lround((c[2] + 1.0f) * 0.5f * width);
            const auto bottom = std::lround((1.0f - c[3]) * 0.5f * height);
            const CoverageKey key
            {
                .Outline = prepared.Outline.get(),
                .Source =
                {
                    c[8], c[9], c[10], c[11],
                },
                .Width = static_cast<uint32_t>(right - left),
                .Height = static_cast<uint32_t>(bottom - top),
            };
            const auto [found, inserted] = lookup.try_emplace(key, entries.size());
            if (inserted)
            {
                entries.push_back(Entry
                {
                    .Key = key,
                    .FirstDraw = i,
                });
            }
            else
            {
                ++entries[found->second].Count;
            }
            entryIndices[i] = found->second;
        }

        // One bounded scratch attachment per Record. Content is rebuilt every time;
        // only idle allocations are reused, so other frames/Record calls stay immutable.
        const auto atlasWidth = std::min(width, 1024u);
        const auto pixelBudget = static_cast<uint64_t>(width) * height / 4;
        const auto atlasHeight = static_cast<uint32_t>(std::min<uint64_t>(2048, pixelBudget / atlasWidth));
        uint32_t x = 0;
        uint32_t y = 0;
        uint32_t rowHeight = 0;
        // A mixed direct/cached text run creates frequent pipeline and texture-heap
        // switches. When reuse exists, rasterize every key and compose one text path.
        // If the complete set does not fit, keep the entire call on the direct path.
        bool hasCoverage = std::ranges::any_of(entries, [](const Entry& entry)
        {
            return entry.Count > 1;
        });
        for (auto& entry : entries)
        {
            const auto w = entry.Key.Width;
            const auto h = entry.Key.Height;
            if (!hasCoverage)
            {
                break;
            }
            if (w == 0 || h == 0 || w > atlasWidth || h > atlasHeight)
            {
                hasCoverage = false;
                break;
            }
            if (x + w > atlasWidth)
            {
                y += rowHeight;
                x = 0;
                rowHeight = 0;
            }
            if (y + h > atlasHeight)
            {
                hasCoverage = false;
                break;
            }
            entry.X = x;
            entry.Y = y;
            entry.Cached = true;
            x += w;
            rowHeight = std::max(rowHeight, h);
        }

        std::shared_ptr<RhiTexture> coverageTexture;
        if (hasCoverage)
        {
            // Remove obsolete idle allocations after a resize, retaining queued resources.
            std::erase_if(m_coveragePages, [&](const CoveragePage& page)
            {
                return page.Texture.use_count() == 1 && (page.Width != atlasWidth || page.Height != atlasHeight);
            });
            const auto idle = std::ranges::find_if(m_coveragePages, [&](const CoveragePage& page)
            {
                return page.Width == atlasWidth && page.Height == atlasHeight && page.Texture.use_count() == 1;
            });
            if (idle != m_coveragePages.end())
            {
                coverageTexture = idle->Texture;
            }
            else
            {
                coverageTexture = std::make_shared<RhiTexture>();
                coverageTexture->Initialize(*m_device, RhiTextureDesc
                {
                    .Width = atlasWidth,
                    .Height = atlasHeight,
                    .Format = RhiTextureFormat::R16Float,
                    .RenderTarget = true,
                });
                m_coveragePages.push_back(CoveragePage
                {
                    .Texture = coverageTexture,
                    .Width = atlasWidth,
                    .Height = atlasHeight,
                });
            }
            std::vector<RhiDrawCommand> coverageDraws;
            for (const auto& entry : entries)
            {
                if (!entry.Cached)
                {
                    continue;
                }
                const auto& prepared = draws[entry.FirstDraw];
                const auto& glyph = GetGlyphData(prepared.Outline);
                RhiDrawCommand draw
                {
                    .Pipeline = m_coveragePipeline,
                    .Constants =
                    {
                        -1, 1, 1, -1, 1, 1, 1, 1,
                        entry.Key.Source[0], entry.Key.Source[1], entry.Key.Source[2], entry.Key.Source[3],
                        static_cast<float>(glyph.Offset),
                    },
                    .ConstantCount = 16,
                    .VertexCount = 6,
                    .Viewport =
                    {
                        .X = entry.X,
                        .Y = entry.Y,
                        .Width = entry.Key.Width,
                        .Height = entry.Key.Height,
                    },
                    .Texture = glyph.Texture,
                };
                coverageDraws.push_back(std::move(draw));
            }
            target->DrawToTexture(coverageTexture, coverageDraws);
        }

        for (std::size_t i = 0; i < draws.size(); ++i)
        {
            const auto& prepared = draws[i];
            const auto* entry = entryIndices[i] != SIZE_MAX ? &entries[entryIndices[i]] : nullptr;
            const bool cached = coverageTexture && entry && entry->Cached;
            const auto* glyph = prepared.Outline && !cached ? &GetGlyphData(prepared.Outline) : nullptr;
            RhiDrawCommand draw
            {
                .Pipeline = glyph ? m_glyphPipeline :
                    (cached ? m_coverageImagePipeline : (prepared.Texture ? m_imagePipeline : m_pipeline)),
                .Constants =
                {
                },
                .ConstantCount = glyph ? 16u : 12u,
                .VertexCount = 6,
                .Viewport =
                {
                    .Width = width,
                    .Height = height,
                },
                .Texture = glyph ? glyph->Texture : (cached ? coverageTexture : prepared.Texture),
                .ColorPass = RhiColorPass::Slate,
            };
            std::copy(prepared.Constants.begin(), prepared.Constants.end(), draw.Constants.begin());
            draw.Constants[12] = glyph ? static_cast<float>(glyph->Offset) : 0.0f;
            if (cached)
            {
                draw.Constants[8] = static_cast<float>(entry->X) / atlasWidth;
                draw.Constants[9] = static_cast<float>(entry->Y) / atlasHeight;
                draw.Constants[10] = static_cast<float>(entry->X + entry->Key.Width) / atlasWidth;
                draw.Constants[11] = static_cast<float>(entry->Y + entry->Key.Height) / atlasHeight;
            }
            target->Draw(draw);
        }
    }

    void SlateRhiRenderer::ClearGlyphCache() noexcept
    {
        m_coveragePages.clear();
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
