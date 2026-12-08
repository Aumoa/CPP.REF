#include "PostProcessRenderer.h"
#include "RhiDevice.h"
#include "ViewRayConstants.h"
#include "FullscreenVertex.generated.h"
#include "ToneMapPixel.generated.h"
#include "ToneMapAutomatic.generated.h"
#include "ToneMapLensFlare.generated.h"
#include "LensFlareVisibility.generated.h"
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

        struct SunProjection
        {
            Vector2f Position;
            Vector2f PixelsPerTangent;
            float EdgeFade;
        };

        std::optional<SunProjection> ProjectSun(const PostProcessView& view, const Vector3f& towardSun)
        {
            const auto& port = view.Viewport;
            const auto rays = MakeViewRayConstants(port, view.View, view.Projection);
            const Vector3f right(rays[0], rays[1], rays[2]);
            const Vector3f up(rays[4], rays[5], rays[6]);
            const Vector3f forward(rays[8], rays[9], rays[10]);
            const float depth = Vector3f::Dot(towardSun, forward);
            if (depth <= 0.0f)
            {
                return std::nullopt;
            }

            const float x = Vector3f::Dot(towardSun, right) / (depth * Vector3f::Dot(right, right));
            const float y = Vector3f::Dot(towardSun, up) / (depth * Vector3f::Dot(up, up));
            const float edge = std::max(std::abs(x), std::abs(y));
            if (edge >= 1.0f)
            {
                return std::nullopt;
            }

            const float fade = std::min((1.0f - edge) * 10.0f, 1.0f);
            const float halfWidth = port.Width * 0.5f;
            const float halfHeight = port.Height * 0.5f;
            return SunProjection
            {
                .Position = Vector2f(port.X + (1.0f + x) * halfWidth, port.Y + (1.0f - y) * halfHeight),
                .PixelsPerTangent = Vector2f(halfWidth / (depth * right.Length()), halfHeight / (depth * up.Length())),
                .EdgeFade = fade * fade * (3.0f - 2.0f * fade),
            };
        }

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
            bool intermediate, const std::shared_ptr<RhiTexture>& exposure = nullptr,
            const std::shared_ptr<RhiTexture>& flare = nullptr)
        {
            const auto shader = flare ? std::span<const unsigned char>(shaders::kToneMapLensFlare) :
                (exposure ? std::span<const unsigned char>(shaders::kToneMapAutomatic) :
                    std::span<const unsigned char>(shaders::kToneMapPixel));
            auto pipeline = std::make_shared<RhiPipeline>();
            pipeline->Initialize(device, RhiPipelineDesc
            {
                .VertexShader = std::as_bytes(std::span(shaders::kFullscreenVertex)),
                .PixelShader = std::as_bytes(shader),
                .WritesTexture = intermediate,
                .TextureFormat = RhiTextureFormat::Rgba8Srgb,
                .Textures =
                {
                    hdr, exposure ? exposure : flare, flare,
                },
                .PixelEntryPoint = flare ? "LensFlarePixel" : (exposure ? "AutomaticPixel" : "PixelMain"),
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
        m_lensFlare.ToneMaps = {};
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
            m_lensFlare.ToneMaps = {};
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

    void PostProcessRenderer::PrepareLensFlare(RhiDevice& device, uint32_t slots, bool automatic, bool intermediate)
    {
        if (slots > m_lensFlare.SlotCount)
        {
            auto visibility = CreateTexture(device, slots, 1, RhiTextureFormat::Rgba16Float);
            auto pipeline = std::make_shared<RhiPipeline>();
            pipeline->Initialize(device, RhiPipelineDesc
            {
                .VertexShader = std::as_bytes(std::span(shaders::kFullscreenVertex)),
                .PixelShader = std::as_bytes(std::span(shaders::kLensFlareVisibility)),
                .WritesTexture = true,
                .TextureFormat = RhiTextureFormat::Rgba16Float,
                .SamplesGBuffer = true,
                .PixelEntryPoint = "VisibilityPixel",
            });
            m_lensFlare = LensFlareResources
            {
                .SlotCount = slots,
                .Visibility = std::move(visibility),
                .VisibilityPipeline = std::move(pipeline),
            };
        }

        auto& toneMap = m_lensFlare.ToneMaps[intermediate];
        if (!toneMap)
        {
            toneMap = CreateToneMapPipeline(device, m_hdrScene, intermediate, automatic ? m_exposure.History : nullptr,
                m_lensFlare.Visibility);
        }
    }

    void PostProcessRenderer::Record(RhiDevice& device, RhiFrame& frame, uint32_t width, uint32_t height,
        std::span<const PostProcessView> views, const RenderSettings& settings, float deltaTime,
        const Vector3f& towardSun, const Vector3f& sunRadiance)
    {
        check(!views.empty() && width != 0 && height != 0);
        PrepareScene(device, width, height);
        if (settings.SmaaEnabled)
        {
            PrepareSmaa(device);
        }

        constexpr std::size_t kExposurePassCount = 3;
        const auto& toneMapping = settings.ToneMapping;
        const bool automatic = toneMapping.Exposure == ExposureMode::Automatic;
        std::array<RhiTexturePass, kExposurePassCount + 5> passes;
        std::size_t passCount = 0;
        if (automatic)
        {
            PrepareExposure(device, views);
            RecordExposure(std::span(passes).first<kExposurePassCount>(), views, toneMapping.ExposureStops, deltaTime);
            passCount += kExposurePassCount;
        }
        else if (m_exposure.History)
        {
            ResetExposure();
        }

        RhiTexturePass visibilityPass
        {
            .Timing = RhiGpuPass::ToneMapping,
        };
        RhiTexturePass tonePass
        {
            .Target = settings.SmaaEnabled ? m_sdrScene : nullptr,
            .Timing = RhiGpuPass::ToneMapping,
        };
        std::array<RhiTexturePass, 3> smaa;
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
        const float manualScale = automatic ? 0.0f : std::exp2(toneMapping.ExposureStops);
        const float flareIntensity = settings.LensFlare.Enabled ? settings.LensFlare.Intensity : 0.0f;
        const bool hasFlareSource = flareIntensity > 0.0f &&
            std::max({sunRadiance[0], sunRadiance[1], sunRadiance[2]}) > 0.0f;
        for (uint32_t slot = 0; slot < views.size(); ++slot)
        {
            const auto& postView = views[slot];
            const auto& view = postView.Viewport;
            RhiDrawCommand draw
            {
                .Pipeline = toneMap,
                .Constants =
                {
                    manualScale, shoulder, static_cast<float>(postView.ExposureSlot),
                },
                .ConstantCount = automatic ? 3u : 2u,
                .VertexCount = 3,
                .Viewport = view,
            };
            const auto sun = hasFlareSource ? ProjectSun(postView, towardSun) : std::nullopt;
            if (sun)
            {
                PrepareLensFlare(device, static_cast<uint32_t>(views.size()), automatic, settings.SmaaEnabled);
                visibilityPass.Target = m_lensFlare.Visibility;
                visibilityPass.Commands.push_back(RhiDrawCommand
                {
                    .Pipeline = m_lensFlare.VisibilityPipeline,
                    .Constants =
                    {
                        static_cast<float>(view.X), static_cast<float>(view.Y),
                        static_cast<float>(view.Width), static_cast<float>(view.Height),
                        sun->Position[0], sun->Position[1], sun->PixelsPerTangent[0], sun->PixelsPerTangent[1],
                        sunRadiance[0], sunRadiance[1], sunRadiance[2], towardSun[1],
                        flareIntensity * sun->EdgeFade,
                    },
                    .ConstantCount = 13,
                    .VertexCount = 3,
                    .Viewport = RhiViewport(slot, 0, 1, 1),
                });
                draw.Pipeline = m_lensFlare.ToneMaps[settings.SmaaEnabled];
                draw.Constants[3] = static_cast<float>(slot);
                draw.Constants[4] = view.X + view.Width * 0.5f;
                draw.Constants[5] = view.Y + view.Height * 0.5f;
                draw.Constants[6] = 1.0f / view.Height;
                draw.Constants[8] = sun->Position[0];
                draw.Constants[9] = sun->Position[1];
                draw.ConstantCount = 10;
            }
            tonePass.Commands.push_back(std::move(draw));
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
        if (visibilityPass.Target)
        {
            passes[passCount++] = std::move(visibilityPass);
        }
        passes[passCount++] = std::move(tonePass);
        if (settings.SmaaEnabled)
        {
            for (auto& pass : smaa)
            {
                passes[passCount++] = std::move(pass);
            }
        }
        frame.SetPostProcess(m_hdrScene, std::span(passes).first(passCount));
    }

    void PostProcessRenderer::ResetExposure() noexcept
    {
        m_exposure = {};
        m_lensFlare.ToneMaps = {};
    }

    void PostProcessRenderer::Shutdown() noexcept
    {
        ResetExposure();
        m_lensFlare = {};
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
