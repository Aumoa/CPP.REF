#include "PostProcessRenderer.h"
#include "RhiDevice.h"
#include "FullscreenVertex.generated.h"
#include "ToneMapPixel.generated.h"
#include "SmaaEdges.generated.h"
#include "SmaaWeights.generated.h"
#include "SmaaBlend.generated.h"
#include <AreaTex.h>
#include <SearchTex.h>
#include <cmath>
#include <vector>

namespace libe
{
    namespace
    {
        std::shared_ptr<RhiTexture> CreateTexture(RhiDevice& device, uint32_t width, uint32_t height,
            RhiTextureFormat format, std::span<const std::byte> pixels = {})
        {
            auto result = std::make_shared<RhiTexture>();
            result->Initialize(device, RhiTextureDesc
            {
                .Width = width,
                .Height = height,
                .Pixels = pixels,
                .Format = format,
                .RenderTarget = pixels.empty(),
            });
            return result;
        }

        std::shared_ptr<RhiTexture> CreateLookup(RhiDevice& device, uint32_t width, uint32_t height,
            const unsigned char* bytes, uint32_t channels)
        {
            std::vector<std::byte> rgba(static_cast<std::size_t>(width) * height * 4);
            for (std::size_t pixel = 0; pixel < static_cast<std::size_t>(width) * height; ++pixel)
            {
                for (uint32_t channel = 0; channel < channels; ++channel)
                {
                    rgba[pixel * 4 + channel] = static_cast<std::byte>(bytes[pixel * channels + channel]);
                }
            }
            return CreateTexture(device, width, height, RhiTextureFormat::Rgba8Unorm, rgba);
        }
    }

    void PostProcessRenderer::PrepareScene(RhiDevice& device, uint32_t width, uint32_t height)
    {
        if (m_width == width && m_height == height)
        {
            return;
        }

        auto hdr = CreateTexture(device, width, height, RhiTextureFormat::Rgba16Float);
        auto pipeline = std::make_shared<RhiPipeline>();
        pipeline->Initialize(device, RhiPipelineDesc
        {
            .VertexShader = std::as_bytes(std::span(shaders::kFullscreenVertex)),
            .PixelShader = std::as_bytes(std::span(shaders::kToneMapPixel)),
            .Textures =
            {
                hdr,
            },
        });

        m_smaaPipelines = {};
        m_edges.reset();
        m_weights.reset();
        m_toneMapToSdr.reset();
        m_sdrScene.reset();
        m_toneMapToOutput = std::move(pipeline);
        m_hdrScene = std::move(hdr);
        m_width = width;
        m_height = height;
    }

    void PostProcessRenderer::PrepareSmaa(RhiDevice& device)
    {
        if (m_sdrScene)
        {
            return;
        }
        if (!m_area)
        {
            const auto area = CreateLookup(device, AREATEX_WIDTH, AREATEX_HEIGHT, areaTexBytes, 2);
            const auto search = CreateLookup(device, SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT, searchTexBytes, 1);
            m_area = area;
            m_search = search;
        }
        auto scene = CreateTexture(device, m_width, m_height, RhiTextureFormat::Rgba8Srgb);
        auto edges = CreateTexture(device, m_width, m_height, RhiTextureFormat::Rgba8Unorm);
        auto weights = CreateTexture(device, m_width, m_height, RhiTextureFormat::Rgba8Unorm);
        auto toneMap = std::make_shared<RhiPipeline>();
        toneMap->Initialize(device, RhiPipelineDesc
        {
            .VertexShader = std::as_bytes(std::span(shaders::kFullscreenVertex)),
            .PixelShader = std::as_bytes(std::span(shaders::kToneMapPixel)),
            .WritesTexture = true,
            .TextureFormat = RhiTextureFormat::Rgba8Srgb,
            .Textures =
            {
                m_hdrScene,
            },
        });

        const std::array<std::span<const unsigned char>, 3> shaders
        {
            shaders::kSmaaEdges, shaders::kSmaaWeights, shaders::kSmaaBlend,
        };
        const std::array<std::array<std::shared_ptr<RhiTexture>, 3>, 3> inputs
        {
            std::array<std::shared_ptr<RhiTexture>, 3>
            {
                scene, nullptr, nullptr,
            },
            std::array<std::shared_ptr<RhiTexture>, 3>
            {
                edges, m_area, m_search,
            },
            std::array<std::shared_ptr<RhiTexture>, 3>
            {
                scene, weights, nullptr,
            },
        };
        decltype(m_smaaPipelines) pipelines;
        for (std::size_t index = 0; index < pipelines.size(); ++index)
        {
            auto pipeline = std::make_shared<RhiPipeline>();
            pipeline->Initialize(device, RhiPipelineDesc
            {
                .VertexShader = std::as_bytes(std::span(shaders::kFullscreenVertex)),
                .PixelShader = std::as_bytes(shaders[index]),
                .WritesTexture = index < 2,
                .TextureFormat = RhiTextureFormat::Rgba8Unorm,
                .Textures = inputs[index],
            });
            pipelines[index] = std::move(pipeline);
        }

        m_toneMapToSdr = std::move(toneMap);
        m_smaaPipelines = std::move(pipelines);
        m_sdrScene = std::move(scene);
        m_edges = std::move(edges);
        m_weights = std::move(weights);
    }

    void PostProcessRenderer::Record(RhiDevice& device, RhiFrame& frame, uint32_t width, uint32_t height,
        std::span<const RhiViewport> views, const RenderSettings& settings)
    {
        check(!views.empty() && width != 0 && height != 0);
        PrepareScene(device, width, height);
        if (settings.SmaaEnabled)
        {
            PrepareSmaa(device);
        }

        const RhiDrawConstants toneConstants
        {
            std::exp2(settings.ToneMapping.ExposureStops),
            settings.ToneMapping.Method == ToneMappingMethod::Neutral ? 1.0f : 0.0f,
        };
        std::array<RhiTexturePass, 4> passes
        {
            RhiTexturePass
            {
                .Target = settings.SmaaEnabled ? m_sdrScene : nullptr,
                .Commands = {},
                .Timing = RhiGpuPass::ToneMapping,
            },
            RhiTexturePass
            {
                .Target = m_edges,
                .Commands = {},
                .Timing = RhiGpuPass::AntiAliasing,
            },
            RhiTexturePass
            {
                .Target = m_weights,
                .Commands = {},
                .Timing = RhiGpuPass::AntiAliasing,
            },
            RhiTexturePass
            {
                .Timing = RhiGpuPass::AntiAliasing,
            },
        };
        const auto& toneMap = settings.SmaaEnabled ? m_toneMapToSdr : m_toneMapToOutput;
        for (const auto& view : views)
        {
            passes.front().Commands.push_back(RhiDrawCommand
            {
                .Pipeline = toneMap,
                .Constants = toneConstants,
                .ConstantCount = 2,
                .VertexCount = 3,
                .Viewport = view,
            });
            if (!settings.SmaaEnabled)
            {
                continue;
            }

            const RhiDrawConstants constants
            {
                1.0f / width, 1.0f / height, static_cast<float>(width), static_cast<float>(height),
                static_cast<float>(view.X), static_cast<float>(view.Y),
                static_cast<float>(view.Width), static_cast<float>(view.Height),
            };
            for (std::size_t stage = 0; stage < m_smaaPipelines.size(); ++stage)
            {
                passes[stage + 1].Commands.push_back(RhiDrawCommand
                {
                    .Pipeline = m_smaaPipelines[stage],
                    .Constants = constants,
                    .ConstantCount = 8,
                    .VertexCount = 3,
                    .Viewport = view,
                });
            }
        }
        frame.SetPostProcess(m_hdrScene, std::span(passes).first(settings.SmaaEnabled ? passes.size() : 1));
    }

    void PostProcessRenderer::Shutdown() noexcept
    {
        m_smaaPipelines = {};
        m_weights.reset();
        m_edges.reset();
        m_toneMapToSdr.reset();
        m_toneMapToOutput.reset();
        m_sdrScene.reset();
        m_hdrScene.reset();
        m_search.reset();
        m_area.reset();
        m_width = 0;
        m_height = 0;
    }
}
