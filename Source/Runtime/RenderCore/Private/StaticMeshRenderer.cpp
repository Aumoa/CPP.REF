#include "StaticMeshRenderer.h"
#include "RhiFrame.h"
#include "RhiDevice.h"
#include "DeferredLightingVertex.h"
#include "DeferredLightingPixel.h"
#include "DeferredRayShadowPixel.h"
#include "DeferredRayAmbientOcclusionPixel.h"
#include "DeferredRayReflectionPixel.h"
#if PLATFORM_MACOS
#include "DeferredAmbientOcclusionCompute.h"
#include "DeferredReflectionCompute.h"
#endif
#include "StaticMeshVertex.h"
#include "StaticMeshPixel.h"
#include "DeferredRayDispatch.h"
#include "DeferredCompositePixel.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace libe
{
    namespace
    {
        std::atomic<uint32_t> s_ambientOcclusionExperiment = 8u;

        constexpr float kDirectionalLightAngularRadiusRadians = 0.05235988f; // Three degrees.

        constexpr std::array kDefaultMeshColor
        {
            0.72f, 0.22f, 0.055f,
        };

        struct MeshDraw
        {
            Matrix4x4f LocalToWorld;
            const Transformf& Transform;
            const std::shared_ptr<RhiPipeline>& Pipeline;
            uint32_t VertexCount;
            const StaticMeshSurface* Surface;
        };

        void WriteMatrix(const Matrix4x4f& matrix, std::span<float, 16> output)
        {
            for (std::size_t row = 0; row < 4; ++row)
            {
                std::copy_n(matrix[row].Values.begin(), 4, output.begin() + row * 4);
            }
        }

        bool HasInvertibleScale(const StaticMeshInstance& instance)
        {
            return std::ranges::all_of(instance.Transform.Scale.Values, [](float scale)
            {
                return scale != 0.0f;
            });
        }

        void RecordGeometry(RhiFrame& target, const StaticMeshView& view, const MeshDraw& draw)
        {
            // The shared factor keeps reciprocals finite for tiny scales and cancels when normalizing.
            float scaleFactor = 1.0f;
            for (const auto scale : draw.Transform.Scale.Values)
            {
                if (scale != 0.0f)
                {
                    scaleFactor = std::min(scaleFactor, std::abs(scale));
                }
            }
            const auto rotation = draw.Transform.Rotation.Normalized();
            RhiDrawConstants constants
            {
            };
            WriteMatrix(draw.LocalToWorld * view.WorldToClip, std::span(constants).first<16>());
            for (std::size_t axis = 0; axis < 3; ++axis)
            {
                constants[16 + axis] = rotation.Imaginary[axis];
                const auto scale = draw.Transform.Scale[axis];
                constants[20 + axis] = scale != 0.0f ? scaleFactor / scale : 0.0f;
            }
            constants[19] = rotation.W;
            constexpr uint32_t kGeometryConstants = 24;
            static_assert(kGeometryConstants + kSurfacePropertySlots * 4 == RhiDrawConstants().size());
            const auto reflectance = draw.Surface ? draw.Surface->Reflectance : SurfaceReflectance();
            const auto roughness = static_cast<uint32_t>(std::round(reflectance.Roughness * 255.0f));
            const auto metallic = static_cast<uint32_t>(std::round(reflectance.Metallic * 255.0f));
            constants[23] = static_cast<float>(roughness | (metallic << 8));
            if (draw.Surface)
            {
                const auto& properties = draw.Surface->Values;
                for (std::size_t index = 0; index < properties.size(); ++index)
                {
                    std::ranges::copy(properties[index], constants.begin() + kGeometryConstants + index * 4);
                }
            }

            target.Draw(RhiDrawCommand
            {
                .Pipeline = draw.Pipeline,
                .Constants = constants,
                .ConstantCount = draw.Surface ? static_cast<uint32_t>(constants.size()) : kGeometryConstants,
                .VertexCount = draw.VertexCount,
                .Viewport = view.Viewport,
            });
        }
    }

    void StaticMeshRenderer::SetAmbientOcclusionExperiment(const AmbientOcclusionQuality& quality) noexcept
    {
        check(quality.RayCount == 16 || quality.RayCount == 8 || quality.RayCount == 4);
        s_ambientOcclusionExperiment.store(quality.RayCount | (quality.HalfResolution ? 32u : 0u) |
            (quality.Enabled ? 0u : 64u), std::memory_order_relaxed);
    }

    AmbientOcclusionQuality StaticMeshRenderer::GetAmbientOcclusionExperiment() noexcept
    {
        const auto value = s_ambientOcclusionExperiment.load(std::memory_order_relaxed);
        return AmbientOcclusionQuality
        {
            .RayCount = value & 31u,
            .HalfResolution = (value & 32u) != 0,
            .Enabled = (value & 64u) == 0,
        };
    }

    void StaticMeshRenderer::RemoveExpiredMeshes()
    {
        std::erase_if(m_meshes, [](const auto& entry)
        {
            return entry.second.Mesh.expired();
        });
        for (auto& entry : m_meshes)
        {
            std::erase_if(entry.second.Surfaces, [](const auto& surface)
            {
                return surface.second.PixelShader.expired();
            });
        }
    }

    StaticMeshRenderer::MeshEntry& StaticMeshRenderer::GetMesh(RhiDevice& device,
        const std::shared_ptr<const StaticMeshData>& data)
    {
        const auto* identity = data.get();
        if (const auto found = m_meshes.find(identity); found != m_meshes.end())
        {
            return found->second;
        }

        const auto& positions = data->Positions;
        const auto& indices = data->Indices;
        const auto& normals = data->Normals;
        if (indices.size() > std::numeric_limits<uint32_t>::max())
        {
            throw std::length_error("Static mesh exceeds the draw vertex limit.");
        }

        // Expand triangles once for the current RHI's immutable vertex input.
        std::vector<RhiVertex> vertices;
        vertices.reserve(indices.size());
        std::shared_ptr<std::vector<RhiRaySurfaceRow>> vertexNormals;
        if (device.GetInfo().SupportsRayQuery || device.GetInfo().SupportsRayDispatch)
        {
            vertexNormals = std::make_shared<std::vector<RhiRaySurfaceRow>>();
            vertexNormals->reserve(indices.size());
        }
        for (std::size_t triangle = 0; triangle < indices.size(); triangle += 3)
        {
            Vector3f faceNormal;
            if (normals.empty())
            {
                const auto& a = positions[indices[triangle]];
                const auto& b = positions[indices[triangle + 1]];
                const auto& c = positions[indices[triangle + 2]];
                const auto cross = Vector3f::Cross(b - a, c - a);
                const float length = cross.Length();
                if (length > 0.0f && std::isfinite(length))
                {
                    faceNormal = cross / length;
                }
            }

            for (std::size_t corner = 0; corner < 3; ++corner)
            {
                const auto index = indices[triangle + corner];
                const auto& position = positions[index];
                const auto& normal = normals.empty() ? faceNormal : normals[index];
                vertices.push_back(
                {
                    .Position = position.Values,
                    .Color = kDefaultMeshColor,
                    .Normal = normal.Values,
                });
                if (vertexNormals)
                {
                    vertexNormals->push_back(
                    {
                        normal[0], normal[1], normal[2], 0.0f,
                    });
                }
            }
        }

        auto pipeline = std::make_shared<RhiPipeline>();
        pipeline->Initialize(device, RhiPipelineDesc
        {
            .Vertices = vertices,
            .VertexShader = std::as_bytes(std::span(shaders::kStaticMeshVertex)),
            .PixelShader = std::as_bytes(std::span(shaders::kStaticMeshPixel)),
            .DepthTest = true,
            .UsesVertexNormal = true,
            .WritesGBuffer = true,
        });
        const auto vertexCount = static_cast<uint32_t>(vertices.size());
        return m_meshes.emplace(identity, MeshEntry
        {
            .Mesh = data,
            .Pipeline = std::move(pipeline),
            .Surfaces = {},
            .VertexNormals = std::move(vertexNormals),
            .VertexCount = vertexCount,
        }).first->second;
    }

    const std::shared_ptr<RhiPipeline>& StaticMeshRenderer::GetSurfacePipeline(RhiDevice& device, MeshEntry& mesh,
        const std::shared_ptr<const std::vector<std::byte>>& pixelShader)
    {
        const auto* identity = pixelShader.get();
        if (const auto found = mesh.Surfaces.find(identity); found != mesh.Surfaces.end())
        {
            return found->second.Pipeline;
        }

        auto pipeline = std::make_shared<RhiPipeline>();
        pipeline->Initialize(device, RhiPipelineDesc
        {
            .Vertices = std::span<const RhiVertex>(),
            .VertexShader = std::as_bytes(std::span(shaders::kStaticMeshVertex)),
            .PixelShader = *pixelShader,
            .DepthTest = true,
            .UsesVertexNormal = true,
            .WritesGBuffer = true,
            .PixelEntryPoint = "GBufferPixel",
            .GeometrySource = mesh.Pipeline,
        });
        return mesh.Surfaces.emplace(identity, SurfacePipeline
        {
            .PixelShader = pixelShader,
            .Pipeline = std::move(pipeline),
        }).first->second.Pipeline;
    }

    void StaticMeshRenderer::Record(RhiDevice& device, RhiFrame& target, std::span<const StaticMeshView> views,
        std::span<const StaticMeshInstance> instances, const DirectionalLight& light)
    {
        if (instances.empty() || views.empty())
        {
            return;
        }

        const auto& deviceInfo = device.GetInfo();
        const bool useRayTracing = (deviceInfo.SupportsRayQuery || deviceInfo.SupportsRayDispatch) &&
            std::ranges::any_of(instances, HasInvertibleScale);
        const bool useRayDispatch = useRayTracing && !deviceInfo.SupportsRayQuery;
        std::vector<MeshDraw> draws;
        draws.reserve(instances.size());
        for (const auto& instance : instances)
        {
            auto& mesh = GetMesh(device, instance.Mesh);
            const auto localToWorld = instance.Transform.GetMatrix();
            const auto* surface = instance.Surface ? &*instance.Surface : nullptr;
            if (useRayTracing && HasInvertibleScale(instance))
            {
                const auto& color = kDefaultMeshColor;
                RhiRayInstance ray
                {
                    .Geometry = mesh.Pipeline,
                    .Transform = {},
                    .VertexNormals = mesh.VertexNormals,
                    .NormalToWorld = {},
                    .SurfaceValues = surface ? surface->Values : SurfacePropertyValues
                    {
                        RhiRaySurfaceRow{color[0], color[1], color[2], 1.0f},
                        RhiRaySurfaceRow{},
                    },
                    .SurfaceInfo =
                    {
                        surface ? static_cast<float>(surface->RayId) : 0.0f,
                        surface ? surface->Reflectance.Roughness : 0.5f,
                        surface ? surface->Reflectance.Metallic : 0.0f,
                        0.0f,
                    },
                };
                const auto& scales = instance.Transform.Scale.Values;
                const float minScale = std::min({std::abs(scales[0]), std::abs(scales[1]), std::abs(scales[2])});
                const auto rotation = instance.Transform.Rotation.Normalized();
                for (std::size_t axis = 0; axis < 3; ++axis)
                {
                    Vector3f basis;
                    basis[axis] = minScale / scales[axis];
                    const auto column = rotation.RotateVector(basis);
                    for (std::size_t row = 0; row < 3; ++row)
                    {
                        ray.NormalToWorld[row][axis] = column[row];
                    }
                }
                for (std::size_t row = 0; row < 3; ++row)
                {
                    for (std::size_t column = 0; column < 4; ++column)
                    {
                        ray.Transform[row * 4 + column] = localToWorld[column][row];
                    }
                }
                target.AddRayInstance(ray);
            }
            draws.push_back(MeshDraw
            {
                .LocalToWorld = localToWorld,
                .Transform = instance.Transform,
                .Pipeline = surface ? GetSurfacePipeline(device, mesh, surface->PixelShader) : mesh.Pipeline,
                .VertexCount = mesh.VertexCount,
                .Surface = surface,
            });
        }

        PreparePipelines(device, useRayTracing, useRayDispatch);
        const auto& lighting = useRayTracing ? m_rayLighting : m_lighting;

        for (const auto& view : views)
        {
            for (const auto& draw : draws)
            {
                RecordGeometry(target, view, draw);
            }

            RhiDrawConstants constants
            {
            };
            const auto clipToWorld = view.WorldToClip.Inverse();
            WriteMatrix(clipToWorld, std::span(constants).first<16>());

            std::copy_n(light.TowardLight.Values.begin(), 3, constants.begin() + 16);
            std::copy_n(light.Radiance.Values.begin(), 3, constants.begin() + 20);
            constants[24] = static_cast<float>(view.Viewport.X);
            constants[25] = static_cast<float>(view.Viewport.Y);
            constants[26] = static_cast<float>(view.Viewport.Width);
            constants[27] = static_cast<float>(view.Viewport.Height);
            check(light.Shadows.RayCount == 16 || light.Shadows.RayCount == 8 || light.Shadows.RayCount == 4);
            check(light.AmbientOcclusion.RayCount == 16 || light.AmbientOcclusion.RayCount == 8 ||
                light.AmbientOcclusion.RayCount == 4);
            // Pack only at the shader boundary; the CPU settings remain explicit.
            constants[23] = static_cast<float>(light.Shadows.RayCount | (light.Shadows.HalfResolution ? 32u : 0u) |
                (light.AmbientOcclusion.RayCount << 6u) | (light.AmbientOcclusion.HalfResolution ? 2048u : 0u) |
                (light.AmbientOcclusion.Enabled ? 0u : 4096u));
            std::ranges::copy(view.CameraPosition.Values, constants.begin() + 28);

            if (useRayTracing)
            {
                constants[19] = std::tan(kDirectionalLightAngularRadiusRadians);
                for (std::size_t index = 0; index < m_rayEffects.size(); ++index)
                {
                    if (index == RayEffectIndex(RhiRayEffect::AmbientOcclusion) && !light.AmbientOcclusion.Enabled)
                    {
                        continue;
                    }

                    auto viewport = view.Viewport;
                    if ((index == RayEffectIndex(RhiRayEffect::Shadow) && light.Shadows.HalfResolution) ||
                        (index == RayEffectIndex(RhiRayEffect::AmbientOcclusion) && light.AmbientOcclusion.HalfResolution))
                    {
                        viewport.Width = (viewport.Width + 1) / 2;
                        viewport.Height = (viewport.Height + 1) / 2;
                    }

                    target.Draw(RhiDrawCommand
                    {
                        .Pipeline = m_rayEffects[index],
                        .Constants = constants,
                        .ConstantCount = 32,
                        .VertexCount = 3,
                        .Viewport = viewport,
                    });
                }
            }

            target.Draw(RhiDrawCommand
            {
                .Pipeline = lighting,
                .Constants = constants,
                .ConstantCount = 32,
                .VertexCount = 3,
                .Viewport = view.Viewport,
                .UsesAmbientOcclusion = light.AmbientOcclusion.Enabled,
            });
        }
    }

    void StaticMeshRenderer::PreparePipelines(RhiDevice& device, bool useRayTracing, bool useRayDispatch)
    {
        auto& lighting = useRayTracing ? m_rayLighting : m_lighting;
        if (useRayTracing && !m_rayEffects[0])
        {
            const std::array<std::span<const unsigned char>, kRayEffectCount> pixels
            {
                shaders::kDeferredRayShadowPixel,
                shaders::kDeferredRayAmbientOcclusionPixel,
                shaders::kDeferredRayReflectionPixel,
            };
            constexpr std::array pixelEntries
            {
                "RayShadowPixel", "RayAmbientOcclusionPixel", "RayReflectionPixel",
            };
#if !PLATFORM_MACOS
            constexpr std::array rayEntries
            {
                "ShadowRayGen", "AmbientOcclusionRayGen", "ReflectionRayGen",
            };
#else
            const std::array<std::span<const unsigned char>, kRayEffectCount> compute
            {
                shaders::kDeferredRayDispatch,
                shaders::kDeferredAmbientOcclusionCompute,
                shaders::kDeferredReflectionCompute,
            };
            constexpr std::array computeEntries
            {
                "ShadowCompute", "AmbientOcclusionCompute", "ReflectionCompute",
            };
#endif
            // Commit the set transactionally: a failed shader/pipeline creation is retryable.
            std::array<std::shared_ptr<RhiPipeline>, kRayEffectCount> effects;
            for (std::size_t index = 0; index < effects.size(); ++index)
            {
                RhiPipelineDesc desc
                {
                    .VertexShader = std::as_bytes(std::span(shaders::kDeferredLightingVertex)),
                    .PixelShader = std::as_bytes(pixels[index]),
                    .SamplesGBuffer = true,
                    .SamplesRayScene = true,
                    .RayEffect = static_cast<RhiRayEffect>(index + 1),
                    .VertexEntryPoint = "LightingVertex",
                    .PixelEntryPoint = pixelEntries[index],
                };
                if (useRayDispatch)
                {
                    desc.VertexShader = {};
                    desc.PixelShader = {};
#if PLATFORM_MACOS
                    desc.RayTracingLibrary = std::as_bytes(compute[index]);
                    desc.RayEntryPoint = computeEntries[index];
#else
                    desc.RayTracingLibrary = std::as_bytes(std::span(shaders::kDeferredRayDispatch));
                    desc.RayEntryPoint = rayEntries[index];
#endif
                }
                auto pipeline = std::make_shared<RhiPipeline>();
                pipeline->Initialize(device, desc);
                effects[index] = std::move(pipeline);
            }
            m_rayEffects = std::move(effects);
        }
        if (!lighting)
        {
            auto pipeline = std::make_shared<RhiPipeline>();
            RhiPipelineDesc lightingDesc
            {
                .VertexShader = std::as_bytes(std::span(shaders::kDeferredLightingVertex)),
                .PixelShader = useRayTracing ? std::as_bytes(std::span<const unsigned char>(shaders::kDeferredCompositePixel))
                    : std::as_bytes(std::span<const unsigned char>(shaders::kDeferredLightingPixel)),
                .SamplesGBuffer = true,
                .SamplesRayScene = false,
                .SamplesRayVisibility = useRayTracing,
                .SamplesRayReflections = useRayTracing,
                .VertexEntryPoint = "LightingVertex",
                .PixelEntryPoint = useRayTracing ? "CompositePixel" : "LightingPixel",
            };
            pipeline->Initialize(device, lightingDesc);
            lighting = std::move(pipeline);
        }

    }

    void StaticMeshRenderer::Shutdown() noexcept
    {
        m_meshes.clear();
        m_lighting.reset();
        m_rayLighting.reset();
        for (auto& effect : m_rayEffects)
        {
            effect.reset();
        }
    }
}
