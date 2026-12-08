#include "PostProcessRenderer.h"
#include "RhiDevice.h"
#include "FullscreenVertex.generated.h"
#include "ToneMapPixel.generated.h"
#include "ToneMapAutomatic.generated.h"
#include "ExposureMeter.generated.h"
#include "ExposureAdapt.generated.h"
#include "ExposureStore.generated.h"
#include "SmaaEdges.generated.h"
#include "SmaaWeights.generated.h"
#include "SmaaBlend.generated.h"
#include <AreaTex.h>
#include <SearchTex.h>
#include <algorithm>
#include <cmath>
#include <vector>

namespace libe
{
    namespace
    {
        constexpr uint32_t kMeterSize = 8;
        constexpr float kBrightAdaptationRate = 3.0f;
        constexpr float kDarkAdaptationRate = 1.0f;
        constexpr float kMaxAdaptationFrameSeconds = 0.25f;

        std::shared_ptr<RhiTexture> CreateTexture(RhiDevice& device, uint32_t width, uint32_t height,
            RhiTextureFormat format, std::span<const std::byte> pixels = {}, bool renderTarget = true)
        {
            auto result = std::make_shared<RhiTexture>();
            result->Initialize(device, RhiTextureDesc
            {
                .Width = width,
                .Height = height,
                .Pixels = pixels,
                .Format = format,
                .RenderTarget = renderTarget,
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
            return CreateTexture(device, width, height, RhiTextureFormat::Rgba8Unorm, rgba, false);
        }

        std::shared_ptr<RhiPipeline> CreateToneMapPipeline(RhiDevice& device, const std::shared_ptr<RhiTexture>& hdr,
            bool intermediate, const std::shared_ptr<RhiTexture>& exposure = nullptr)
        {
            const auto shader = exposure ? std::span<const unsigned char>(shaders::kToneMapAutomatic)
                : std::span<const unsigned char>(shaders::kToneMapPixel);
            auto pipeline = std::make_shared<RhiPipeline>();
            pipeline->Initialize(device, RhiPipelineDesc
            {
                .VertexShader = std::as_bytes(std::span(shaders::kFullscreenVertex)),
                .PixelShader = std::as_bytes(shader),
                .WritesTexture = intermediate,
                .TextureFormat = RhiTextureFormat::Rgba8Srgb,
                .Textures =
                {
                    hdr, exposure,
                },
                .PixelEntryPoint = exposure ? "AutomaticPixel" : "PixelMain",
            });
            return pipeline;
        }

        std::shared_ptr<RhiPipeline> CreateExposurePipeline(RhiDevice& device, std::span<const unsigned char> shader,
            std::string_view entryPoint, const std::shared_ptr<RhiTexture>& input,
            const std::shared_ptr<RhiTexture>& history = nullptr)
        {
            auto pipeline = std::make_shared<RhiPipeline>();
            pipeline->Initialize(device, RhiPipelineDesc
            {
                .VertexShader = std::as_bytes(std::span(shaders::kFullscreenVertex)),
                .PixelShader = std::as_bytes(shader),
                .WritesTexture = true,
                .TextureFormat = RhiTextureFormat::R32Float,
                .Textures =
                {
                    input, history,
                },
                .PixelEntryPoint = entryPoint,
            });
            return pipeline;
        }
    }

    void PostProcessRenderer::PrepareScene(RhiDevice& device, uint32_t width, uint32_t height)
    {
        if (m_width == width && m_height == height)
        {
            return;
        }

        auto hdr = CreateTexture(device, width, height, RhiTextureFormat::Rgba16Float);
        auto pipeline = CreateToneMapPipeline(device, hdr, false);

        m_smaaPipelines = {};
        m_edges.reset();
        m_weights.reset();
        m_toneMapToSdr.reset();
        m_sdrScene.reset();
        m_exposure.MeterPipeline.reset();
        m_exposure.ToneMapToOutput.reset();
        m_exposure.ToneMapToSdr.reset();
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
        auto toneMap = CreateToneMapPipeline(device, m_hdrScene, true);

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

    void PostProcessRenderer::PrepareExposure(RhiDevice& device, std::span<const PostProcessView> views)
    {
        // Reserve the normal Scene View and Game View slots even when only one is visible.
        uint32_t slots = 2;
        for (const auto& view : views)
        {
            slots = std::max(slots, view.ExposureSlot + 1);
        }
        if (slots > m_exposure.SlotCount)
        {
            const std::vector<float> initialHistory(slots, 0.0f);
            ExposureResources exposure;
            exposure.SlotCount = slots;
            exposure.Meter = CreateTexture(device, kMeterSize * slots, kMeterSize, RhiTextureFormat::R32Float);
            exposure.Next = CreateTexture(device, slots, 1, RhiTextureFormat::R32Float);
            exposure.History = CreateTexture(device, slots, 1, RhiTextureFormat::R32Float,
                std::as_bytes(std::span(initialHistory)));
            exposure.AdaptPipeline = CreateExposurePipeline(device, shaders::kExposureAdapt, "AdaptPixel", exposure.Meter,
                exposure.History);
            exposure.StorePipeline = CreateExposurePipeline(device, shaders::kExposureStore, "StorePixel", exposure.Next);
            m_exposure = std::move(exposure);
        }
        if (!m_exposure.MeterPipeline)
        {
            auto meter = CreateExposurePipeline(device, shaders::kExposureMeter, "MeterPixel", m_hdrScene);
            auto output = CreateToneMapPipeline(device, m_hdrScene, false, m_exposure.History);
            auto intermediate = CreateToneMapPipeline(device, m_hdrScene, true, m_exposure.History);
            m_exposure.MeterPipeline = std::move(meter);
            m_exposure.ToneMapToOutput = std::move(output);
            m_exposure.ToneMapToSdr = std::move(intermediate);
        }
    }

    void PostProcessRenderer::RecordExposure(std::span<RhiTexturePass, 3> passes,
        std::span<const PostProcessView> views, float manualStops, float deltaTime) const
    {
        const float seconds = std::clamp(deltaTime, 0.0f, kMaxAdaptationFrameSeconds);
        const RhiDrawConstants adapt
        {
            0, 0, 0, 0,
            std::clamp(manualStops, ToneMappingSettings::kMinExposureStops, ToneMappingSettings::kMaxExposureStops),
            ToneMappingSettings::kMinExposureStops, ToneMappingSettings::kMaxExposureStops,
            -std::expm1(-kDarkAdaptationRate * seconds), -std::expm1(-kBrightAdaptationRate * seconds),
        };
        passes[0].Target = m_exposure.Meter;
        passes[1].Target = m_exposure.Next;
        passes[2].Target = m_exposure.History;
        for (auto& pass : passes)
        {
            pass.Timing = RhiGpuPass::ToneMapping;
        }

        for (const auto& view : views)
        {
            const auto& port = view.Viewport;
            passes[0].Commands.push_back(RhiDrawCommand
            {
                .Pipeline = m_exposure.MeterPipeline,
                .Constants =
                {
                    static_cast<float>(port.X), static_cast<float>(port.Y),
                    static_cast<float>(port.Width), static_cast<float>(port.Height),
                },
                .ConstantCount = 4,
                .VertexCount = 3,
                .Viewport = RhiViewport(view.ExposureSlot * kMeterSize, 0, kMeterSize, kMeterSize),
            });
            passes[1].Commands.push_back(RhiDrawCommand
            {
                .Pipeline = m_exposure.AdaptPipeline,
                .Constants = adapt,
                .ConstantCount = 9,
                .VertexCount = 3,
                .Viewport = RhiViewport(view.ExposureSlot, 0, 1, 1),
            });
        }
        // Publish history in the submitted command stream. Skipped frames do not advance history.
        passes[2].Commands.push_back(RhiDrawCommand
        {
            .Pipeline = m_exposure.StorePipeline,
            .Constants = {},
            .ConstantCount = 0,
            .VertexCount = 3,
            .Viewport = RhiViewport(0, 0, m_exposure.SlotCount, 1),
        });
    }

    void PostProcessRenderer::Record(RhiDevice& device, RhiFrame& frame, uint32_t width, uint32_t height,
        std::span<const PostProcessView> views, const RenderSettings& settings, float deltaTime)
    {
        check(!views.empty() && width != 0 && height != 0);
        PrepareScene(device, width, height);
        if (settings.SmaaEnabled)
        {
            PrepareSmaa(device);
        }

        constexpr std::size_t kTonePass = 3;
        const auto& toneMapping = settings.ToneMapping;
        const bool automatic = toneMapping.Exposure == ExposureMode::Automatic;
        std::array<RhiTexturePass, kTonePass + 4> passes;
        if (automatic)
        {
            PrepareExposure(device, views);
            RecordExposure(std::span(passes).first<kTonePass>(), views, toneMapping.ExposureStops, deltaTime);
        }
        else if (m_exposure.History)
        {
            ResetExposure();
        }

        auto& tonePass = passes[kTonePass];
        tonePass.Target = settings.SmaaEnabled ? m_sdrScene : nullptr;
        tonePass.Timing = RhiGpuPass::ToneMapping;
        auto smaa = std::span(passes).subspan<kTonePass + 1, 3>();
        if (settings.SmaaEnabled)
        {
            smaa[0].Target = m_edges;
            smaa[1].Target = m_weights;
            for (auto& pass : smaa)
            {
                pass.Timing = RhiGpuPass::AntiAliasing;
            }
        }

        const auto& output = automatic ? m_exposure.ToneMapToOutput : m_toneMapToOutput;
        const auto& intermediate = automatic ? m_exposure.ToneMapToSdr : m_toneMapToSdr;
        const auto& toneMap = settings.SmaaEnabled ? intermediate : output;
        const float shoulder = toneMapping.Method == ToneMappingMethod::Neutral ? 1.0f : 0.0f;
        const float manualScale = automatic ? 1.0f : std::exp2(toneMapping.ExposureStops);
        for (const auto& postView : views)
        {
            const auto& view = postView.Viewport;
            tonePass.Commands.push_back(RhiDrawCommand
            {
                .Pipeline = toneMap,
                .Constants =
                {
                    manualScale, shoulder, static_cast<float>(postView.ExposureSlot),
                },
                .ConstantCount = automatic ? 3u : 2u,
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
                smaa[stage].Commands.push_back(RhiDrawCommand
                {
                    .Pipeline = m_smaaPipelines[stage],
                    .Constants = constants,
                    .ConstantCount = 8,
                    .VertexCount = 3,
                    .Viewport = view,
                });
            }
        }
        const std::size_t firstPass = automatic ? 0 : kTonePass;
        const std::size_t endPass = settings.SmaaEnabled ? passes.size() : kTonePass + 1;
        frame.SetPostProcess(m_hdrScene, std::span(passes).subspan(firstPass, endPass - firstPass));
    }

    void PostProcessRenderer::ResetExposure() noexcept
    {
        m_exposure = {};
    }

    void PostProcessRenderer::Shutdown() noexcept
    {
        ResetExposure();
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
