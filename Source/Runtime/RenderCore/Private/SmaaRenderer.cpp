#include "SmaaRenderer.h"
#include "RhiDevice.h"
#include "SmaaVertex.generated.h"
#include "SmaaEdges.generated.h"
#include "SmaaWeights.generated.h"
#include "SmaaBlend.generated.h"
#include "SmaaCopy.generated.h"
#include <AreaTex.h>
#include <SearchTex.h>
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

    void SmaaRenderer::Record(RhiDevice& device, RhiFrame& frame, uint32_t width, uint32_t height,
        std::span<const RhiViewport> views)
    {
        if (views.empty())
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
        if (m_width != width || m_height != height)
        {
            const auto scene = CreateTexture(device, width, height, RhiTextureFormat::Rgba8Srgb);
            const auto edges = CreateTexture(device, width, height, RhiTextureFormat::Rgba8Unorm);
            const auto weights = CreateTexture(device, width, height, RhiTextureFormat::Rgba8Unorm);
            const std::array<std::span<const unsigned char>, 4> shaders
            {
                shaders::kSmaaEdges, shaders::kSmaaWeights, shaders::kSmaaBlend, shaders::kSmaaCopy,
            };
            const std::array<std::array<std::shared_ptr<RhiTexture>, 3>, 4> inputs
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
                std::array<std::shared_ptr<RhiTexture>, 3>
                {
                    scene, nullptr, nullptr,
                },
            };
            std::array<std::shared_ptr<RhiPipeline>, 4> pipelines;
            for (std::size_t index = 0; index < pipelines.size(); ++index)
            {
                auto pipeline = std::make_shared<RhiPipeline>();
                pipeline->Initialize(device, RhiPipelineDesc
                {
                    .VertexShader = std::as_bytes(std::span(shaders::kSmaaVertex)),
                    .PixelShader = std::as_bytes(shaders[index]),
                    .WritesTexture = index < 2,
                    .TextureFormat = RhiTextureFormat::Rgba8Unorm,
                    .Textures = inputs[index],
                    .PixelEntryPoint = index == 3 ? "CopyPixel" : "PixelMain",
                });
                pipelines[index] = std::move(pipeline);
            }
            m_pipelines = std::move(pipelines);
            m_scene = scene;
            m_edges = edges;
            m_weights = weights;
            m_width = width;
            m_height = height;
        }

        std::array<RhiTexturePass, 3> passes
        {
            RhiTexturePass
            {
                .Target = m_edges,
                .Commands = {},
            },
            RhiTexturePass
            {
                .Target = m_weights,
                .Commands = {},
            },
            RhiTexturePass
            {
            },
        };
        // Preserve the clear color and all regions outside the view rectangles.
        passes[2].Commands.push_back(RhiDrawCommand
        {
            .Pipeline = m_pipelines[3],
            .Constants = {},
            .ConstantCount = 0,
            .VertexCount = 3,
            .Viewport =
            {
                0, 0, width, height,
            },
        });
        for (const auto& view : views)
        {
            const RhiDrawConstants constants
            {
                1.0f / width, 1.0f / height, static_cast<float>(width), static_cast<float>(height),
                static_cast<float>(view.X), static_cast<float>(view.Y),
                static_cast<float>(view.Width), static_cast<float>(view.Height),
            };
            for (std::size_t stage = 0; stage < passes.size(); ++stage)
            {
                passes[stage].Commands.push_back(RhiDrawCommand
                {
                    .Pipeline = m_pipelines[stage],
                    .Constants = constants,
                    .ConstantCount = 8,
                    .VertexCount = 3,
                    .Viewport = view,
                });
            }
        }
        frame.SetPostProcess(m_scene, passes);
    }

    void SmaaRenderer::Shutdown() noexcept
    {
        m_pipelines = {};
        m_weights.reset();
        m_edges.reset();
        m_scene.reset();
        m_search.reset();
        m_area.reset();
        m_width = 0;
        m_height = 0;
    }
}
