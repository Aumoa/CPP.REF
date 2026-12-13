#include "LightingEffectPass.h"
#include "PlatformDefines.h"
#include "RhiDevice.h"
#include "DeferredLightingVertex.generated.h"
#include "DeferredRayShadowPixel.generated.h"
#include "DeferredRayAmbientOcclusionPixel.generated.h"
#include "DeferredRayReflectionPixel.generated.h"
#include "DeferredRayDispatch.generated.h"
#include "ShadowMapVertex.generated.h"
#include "ShadowMapVisibility.generated.h"
#include "ScreenAmbientOcclusion.generated.h"
#include "ScreenReflection.generated.h"
#if PLATFORM_MACOS || PLATFORM_IOS
#include "DeferredAmbientOcclusionCompute.generated.h"
#include "DeferredReflectionCompute.generated.h"
#endif
#include <algorithm>
#include <cmath>
#include <limits>

namespace libe
{
    namespace
    {
        void WriteMatrix(const Matrix4x4f& matrix, RhiDrawConstants& constants)
        {
            for (std::size_t row = 0; row < 4; ++row)
            {
                std::ranges::copy(matrix[row].Values, constants.begin() + row * 4);
            }
        }

        class FullscreenEffectPass : public LightingEffectPass
        {
        public:
            FullscreenEffectPass(RhiDevice& device, RhiLightingEffect output, bool rayTracing)
                : m_output(output), m_rayTracing(rayTracing)
            {
                const auto index = LightingEffectIndex(output);
                const std::array<std::span<const unsigned char>, kOpaqueLightingEffectCount> rayPixels
                {
                    shaders::kDeferredRayShadowPixel, shaders::kDeferredRayAmbientOcclusionPixel,
                    shaders::kDeferredRayReflectionPixel,
                };
                const std::array<std::span<const unsigned char>, kOpaqueLightingEffectCount> rasterPixels
                {
                    shaders::kShadowMapVisibility, shaders::kScreenAmbientOcclusion, shaders::kScreenReflection,
                };
                constexpr std::array rayEntries
                {
                    "RayShadowPixel", "RayAmbientOcclusionPixel", "RayReflectionPixel",
                };
                constexpr std::array rasterEntries
                {
                    "ShadowMapPixel", "SsaoPixel", "SsrPixel",
                };
                RhiPipelineDesc desc
                {
                    .VertexShader = std::as_bytes(std::span(shaders::kDeferredLightingVertex)),
                    .PixelShader = std::as_bytes(rayTracing ? rayPixels[index] : rasterPixels[index]),
                    .SamplesTexture = rayTracing && output == RhiLightingEffect::Reflection,
                    .SamplesDepthMap = !rayTracing && output == RhiLightingEffect::Shadow,
                    .SamplesGBuffer = true,
                    .SamplesRayScene = rayTracing,
                    .LightingEffect = output,
                    .VertexEntryPoint = "LightingVertex",
                    .PixelEntryPoint = rayTracing ? rayEntries[index] : rasterEntries[index],
                };
                if (rayTracing && !device.GetInfo().SupportsRayQuery)
                {
                    desc.VertexShader = {};
                    desc.PixelShader = {};
#if PLATFORM_MACOS || PLATFORM_IOS
                    const std::array<std::span<const unsigned char>, kOpaqueLightingEffectCount> kernels
                    {
                        shaders::kDeferredRayDispatch, shaders::kDeferredAmbientOcclusionCompute,
                        shaders::kDeferredReflectionCompute,
                    };
                    constexpr std::array entries
                    {
                        "ShadowCompute", "AmbientOcclusionCompute", "ReflectionCompute",
                    };
                    desc.RayTracingLibrary = std::as_bytes(kernels[index]);
                    desc.RayEntryPoint = entries[index];
#else
                    constexpr std::array entries
                    {
                        "ShadowRayGen", "AmbientOcclusionRayGen", "ReflectionRayGen",
                    };
                    desc.RayTracingLibrary = std::as_bytes(std::span(shaders::kDeferredRayDispatch));
                    desc.RayEntryPoint = entries[index];
#endif
                }
                m_pipeline = std::make_shared<RhiPipeline>();
                m_pipeline->Initialize(device, desc);
            }

            virtual bool RequiresRayScene() const noexcept override
            {
                return m_rayTracing;
            }

            virtual void Record(const LightingEffectContext& context) override
            {
                for (std::size_t index = 0; index < context.Views.size(); ++index)
                {
                    RecordView(context, index, context.Constants[index]);
                }
            }

        protected:
            void RecordView(const LightingEffectContext& context, std::size_t index,
                const RhiDrawConstants& constants)
            {
                auto viewport = context.Views[index].Viewport;
                if (m_rayTracing && ((m_output == RhiLightingEffect::Shadow && context.Shadows.HalfResolution) ||
                    (m_output == RhiLightingEffect::AmbientOcclusion && context.AmbientOcclusion.HalfResolution)))
                {
                    viewport.Width = (viewport.Width + 1) / 2;
                    viewport.Height = (viewport.Height + 1) / 2;
                }
                context.Frame.Draw(RhiDrawCommand
                {
                    .Pipeline = m_pipeline,
                    .Constants = constants,
                    .ConstantCount = 32,
                    .VertexCount = 3,
                    .Viewport = viewport,
                    .Texture = m_rayTracing && m_output == RhiLightingEffect::Reflection ? context.RayColors : nullptr,
                });
            }

        private:
            RhiLightingEffect m_output;
            bool m_rayTracing;
            std::shared_ptr<RhiPipeline> m_pipeline;
        };

        class ShadowMapPass final : public FullscreenEffectPass
        {
        public:
            explicit ShadowMapPass(RhiDevice& device)
                : FullscreenEffectPass(device, RhiLightingEffect::Shadow, false)
            {
            }

            virtual void Record(const LightingEffectContext& context) override
            {
                if (context.Geometry.empty())
                {
                    return;
                }
                // A single light-space map is shared by every view of the same scene.
                const auto light = context.Light.TowardLight.LengthSquared() > 0.0f
                    ? context.Light.TowardLight.Normalized() : Vector3f(0.0f, 1.0f, 0.0f);
                const auto up = std::abs(light[1]) < 0.95f
                    ? Vector3f(0.0f, 1.0f, 0.0f) : Vector3f(1.0f, 0.0f, 0.0f);
                const auto x = Vector3f::Cross(up, light).Normalized();
                const auto y = Vector3f::Cross(light, x);
                Matrix4x4f basis(
                    x[0], y[0], light[0], 0.0f,
                    x[1], y[1], light[1], 0.0f,
                    x[2], y[2], light[2], 0.0f,
                    0.0f, 0.0f, 0.0f, 1.0f);
                Vector3f minimum(std::numeric_limits<float>::infinity());
                Vector3f maximum(-std::numeric_limits<float>::infinity());
                for (const auto& geometry : context.Geometry)
                {
                    if (geometry.IsCameraOnly)
                    {
                        continue;
                    }
                    const auto toLight = geometry.LocalToWorld * basis;
                    const auto half = (geometry.Maximum - geometry.Minimum) * 0.5f;
                    const auto center = toLight.TransformPoint(geometry.Minimum + half);
                    for (std::size_t axis = 0; axis < 3; ++axis)
                    {
                        const float extent = std::abs(toLight[0][axis]) * half[0] +
                            std::abs(toLight[1][axis]) * half[1] + std::abs(toLight[2][axis]) * half[2];
                        minimum[axis] = std::min(minimum[axis], center[axis] - extent);
                        maximum[axis] = std::max(maximum[axis], center[axis] + extent);
                    }
                }
                const auto span = maximum - minimum;
                const auto middle = (minimum + maximum) * 0.5f;
                const float padding = std::max(0.1f, span[2] * 0.01f);
                basis[3][0] = -middle[0];
                basis[3][1] = -middle[1];
                basis[3][2] = -maximum[2] - padding;
                const auto worldToShadow = basis * Matrix4x4f::OrthographicRightHanded(
                    std::max(1.0f, span[0] * 1.02f), std::max(1.0f, span[1] * 1.02f), 0.0f, span[2] + 2.0f * padding);
                std::erase_if(m_geometry, [](const auto& entry)
                {
                    return entry.second.Mesh.expired();
                });
                for (const auto& geometry : context.Geometry)
                {
                    if (geometry.IsCameraOnly)
                    {
                        continue;
                    }
                    auto& cached = m_geometry[geometry.Pipeline.get()];
                    if (!cached.Pipeline)
                    {
                        auto pipeline = std::make_shared<RhiPipeline>();
                        pipeline->Initialize(context.Device, RhiPipelineDesc
                        {
                            .VertexShader = std::as_bytes(std::span(shaders::kShadowMapVertex)),
                            .DepthTest = true,
                            .DepthOnly = true,
                            .VertexEntryPoint = "ShadowMapVertex",
                            .GeometrySource = geometry.Pipeline,
                        });
                        cached = DepthGeometry
                        {
                            .Mesh = geometry.Source,
                            .Pipeline = std::move(pipeline),
                        };
                    }
                    RhiDrawConstants constants
                    {
                    };
                    WriteMatrix(geometry.LocalToWorld * worldToShadow, constants);
                    context.Frame.Draw(RhiDrawCommand
                    {
                        .Pipeline = cached.Pipeline,
                        .Constants = constants,
                        .ConstantCount = 16,
                        .VertexCount = geometry.VertexCount,
                        .Viewport =
                        {
                            .Width = RhiDepthMapPass::kResolution,
                            .Height = RhiDepthMapPass::kResolution,
                        },
                    });
                }
                for (std::size_t index = 0; index < context.Views.size(); ++index)
                {
                    auto constants = context.Constants[index];
                    WriteMatrix(context.Views[index].WorldToClip.Inverse() * worldToShadow, constants);
                    RecordView(context, index, constants);
                }
            }

        private:
            struct DepthGeometry
            {
                std::weak_ptr<const void> Mesh;
                std::shared_ptr<RhiPipeline> Pipeline;
            };
            std::unordered_map<const RhiPipeline*, DepthGeometry> m_geometry;
        };
    }

    std::unique_ptr<LightingEffectPass> CreateLightingEffectPass(RhiDevice& device,
        RhiLightingEffect output, LightingEffectMethod method)
    {
        if (method == LightingEffectMethod::Disabled)
        {
            return nullptr;
        }
        const bool supportsRays = device.GetInfo().SupportsRayQuery || device.GetInfo().SupportsRayDispatch;
        const bool rayTracing = method == LightingEffectMethod::RayTraced && supportsRays;
        if (!rayTracing && output == RhiLightingEffect::Shadow)
        {
            return std::make_unique<ShadowMapPass>(device);
        }
        return std::make_unique<FullscreenEffectPass>(device, output, rayTracing);
    }
}
