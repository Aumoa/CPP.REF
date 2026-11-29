#include "StaticMeshRenderer.h"
#include "RhiFrame.h"
#include "RhiDevice.h"
#include "DeferredLightingVertex.h"
#include "DeferredLightingPixel.h"
#include "DepthHierarchyPixel.h"
#include "SceneColorPixel.h"
#include "DeferredRayLightingPixel.h"
#include "DeferredRayVisibilityPixel.h"
#include "StaticMeshVertex.h"
#include "StaticMeshPixel.h"
#include "StaticMeshDepthVertex.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace libe
{
    namespace
    {
        constexpr float kDirectionalLightAngularRadiusRadians = 0.05235988f; // Three degrees.

        constexpr std::array kDefaultMeshColor
        {
            0.72f, 0.22f, 0.055f,
        };

        struct LightProjection
        {
            Matrix4x4f WorldToShadow;
            Vector2f PenumbraTexelsPerDepth;
        };

        struct MeshDraw
        {
            Matrix4x4f LocalToWorld;
            const Transformf& Transform;
            const std::shared_ptr<RhiPipeline>& Pipeline;
            const std::shared_ptr<RhiPipeline>& DepthPipeline;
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

        Matrix4x4f MakeLightBasis(const Vector3f& towardLight)
        {
            const auto up = std::abs(towardLight[1]) < 0.95f
                ? Vector3f(0.0f, 1.0f, 0.0f) : Vector3f(1.0f, 0.0f, 0.0f);
            const auto x = Vector3f::Cross(up, towardLight).Normalized();
            const auto y = Vector3f::Cross(towardLight, x);
            return Matrix4x4f(
                x[0], y[0], towardLight[0], 0.0f,
                x[1], y[1], towardLight[1], 0.0f,
                x[2], y[2], towardLight[2], 0.0f,
                0.0f, 0.0f, 0.0f, 1.0f);
        }

        bool HasInvertibleScale(const StaticMeshInstance& instance)
        {
            return std::ranges::all_of(instance.Transform.Scale.Values, [](float scale)
            {
                return scale != 0.0f;
            });
        }

        void ExtendLightBounds(const Matrix4x4f& localToLight, const Vector3f& localMin, const Vector3f& localMax,
            Vector3f& minimum, Vector3f& maximum)
        {
            // Transform the local AABB center and project its half-extents onto each light axis.
            const auto halfExtent = (localMax - localMin) * 0.5f;
            const auto center = localToLight.TransformPoint(localMin + halfExtent);
            for (std::size_t axis = 0; axis < 3; ++axis)
            {
                const float extent = std::abs(localToLight[0][axis]) * halfExtent[0] +
                    std::abs(localToLight[1][axis]) * halfExtent[1] +
                    std::abs(localToLight[2][axis]) * halfExtent[2];
                minimum[axis] = std::min(minimum[axis], center[axis] - extent);
                maximum[axis] = std::max(maximum[axis], center[axis] + extent);
            }
        }

        LightProjection FitLightProjection(Matrix4x4f worldToLight, const Vector3f& minimum, const Vector3f& maximum)
        {
            // Reserve padding for the PCF kernel and degenerate bounds such as a single plane.
            const auto span = maximum - minimum;
            const auto middle = minimum + span * 0.5f;
            const float width = std::max(1.0f, span[0] * 1.02f);
            const float height = std::max(1.0f, span[1] * 1.02f);
            const float depthPadding = std::max(0.1f, span[2] * 0.01f);
            const float depthRange = span[2] + 2.0f * depthPadding;
            worldToLight[3][0] = -middle[0];
            worldToLight[3][1] = -middle[1];
            worldToLight[3][2] = -(maximum[2] + depthPadding);

            // Orthographic depth is linear. Convert a normalized depth gap to a penumbra radius in texels.
            const float spread = depthRange * std::tan(kDirectionalLightAngularRadiusRadians) *
                RhiDepthMapPass::kResolution;
            return LightProjection
            {
                .WorldToShadow = worldToLight * Matrix4x4f::OrthographicRightHanded(width, height, 0.0f, depthRange),
                .PenumbraTexelsPerDepth = Vector2f(spread / width, spread / height),
            };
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
        auto minimum = positions[indices.front()];
        auto maximum = minimum;
        std::vector<RhiVertex> vertices;
        vertices.reserve(indices.size());
        std::shared_ptr<std::vector<RhiRaySurfaceRow>> vertexNormals;
        if (device.GetInfo().SupportsRayQuery)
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
                for (std::size_t axis = 0; axis < 3; ++axis)
                {
                    minimum[axis] = std::min(minimum[axis], position[axis]);
                    maximum[axis] = std::max(maximum[axis], position[axis]);
                }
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
        auto depthPipeline = std::make_shared<RhiPipeline>();
        depthPipeline->Initialize(device, RhiPipelineDesc
        {
            .Vertices = std::span<const RhiVertex>(),
            .VertexShader = std::as_bytes(std::span(shaders::kStaticMeshDepthVertex)),
            .PixelShader = std::span<const std::byte>(),
            .DepthTest = true,
            .DepthOnly = true,
            .VertexEntryPoint = "DepthVertex",
            .GeometrySource = pipeline,
        });

        const auto vertexCount = static_cast<uint32_t>(vertices.size());
        return m_meshes.emplace(identity, MeshEntry
        {
            .Mesh = data,
            .Pipeline = std::move(pipeline),
            .DepthPipeline = std::move(depthPipeline),
            .Surfaces = {},
            .VertexNormals = std::move(vertexNormals),
            .BoundsMin = minimum,
            .BoundsMax = maximum,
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
        std::span<const StaticMeshInstance> instances, const DirectionalLight& light, bool allowRayTracing)
    {
        if (instances.empty() || views.empty())
        {
            return;
        }

        const bool castsShadows = std::ranges::any_of(light.Radiance.Values, [](float channel)
        {
            return channel > 0.0f;
        });
        const bool useRayQueries = allowRayTracing && device.GetInfo().SupportsRayQuery &&
            std::ranges::all_of(instances, HasInvertibleScale);
        const bool useDepthMap = castsShadows && !useRayQueries;
        const auto worldToLight = useDepthMap ? MakeLightBasis(light.TowardLight) : Matrix4x4f::Identity();
        Vector3f minimum(std::numeric_limits<float>::infinity());
        Vector3f maximum(-std::numeric_limits<float>::infinity());
        std::vector<MeshDraw> draws;
        draws.reserve(instances.size());
        for (const auto& instance : instances)
        {
            auto& mesh = GetMesh(device, instance.Mesh);
            const auto localToWorld = instance.Transform.GetMatrix();
            if (useDepthMap)
            {
                ExtendLightBounds(localToWorld * worldToLight, mesh.BoundsMin, mesh.BoundsMax, minimum, maximum);
            }
            const auto* surface = instance.Surface ? &*instance.Surface : nullptr;
            if (useRayQueries)
            {
                const auto& color = surface ? surface->ReflectionTint : kDefaultMeshColor;
                RhiRayInstance ray
                {
                    .Geometry = mesh.Pipeline,
                    .Transform = {},
                    .VertexNormals = mesh.VertexNormals,
                    .NormalToWorld = {},
                    .BaseColorAndMetallic =
                    {
                        color[0], color[1], color[2],
                        surface ? (surface->IsUnlit ? -1.0f : surface->Reflectance.Metallic) : 0.0f,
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
                .DepthPipeline = mesh.DepthPipeline,
                .VertexCount = mesh.VertexCount,
                .Surface = surface,
            });
        }

        auto& lighting = useRayQueries ? m_rayLighting : m_lighting;
        if (useRayQueries && !m_rayVisibility)
        {
            auto pipeline = std::make_shared<RhiPipeline>();
            pipeline->Initialize(device, RhiPipelineDesc
            {
                .Vertices = std::span<const RhiVertex>(),
                .VertexShader = std::as_bytes(std::span(shaders::kDeferredLightingVertex)),
                .PixelShader = std::as_bytes(std::span(shaders::kDeferredRayVisibilityPixel)),
                .SamplesGBuffer = true,
                .SamplesRayScene = true,
                .WritesRayVisibility = true,
                .VertexEntryPoint = "LightingVertex",
                .PixelEntryPoint = "RayVisibilityPixel",
            });
            m_rayVisibility = std::move(pipeline);
        }
        if (!useRayQueries && !m_depthHierarchy)
        {
            auto pipeline = std::make_shared<RhiPipeline>();
            pipeline->Initialize(device, RhiPipelineDesc
            {
                .Vertices = std::span<const RhiVertex>(),
                .VertexShader = std::as_bytes(std::span(shaders::kDeferredLightingVertex)),
                .PixelShader = std::as_bytes(std::span(shaders::kDepthHierarchyPixel)),
                .SamplesGBuffer = true,
                .WritesDepthHierarchy = true,
                .VertexEntryPoint = "LightingVertex",
                .PixelEntryPoint = "DepthHierarchyPixel",
            });
            m_depthHierarchy = std::move(pipeline);
        }
        if (!useRayQueries && !m_sceneColor)
        {
            auto pipeline = std::make_shared<RhiPipeline>();
            pipeline->Initialize(device, RhiPipelineDesc
            {
                .Vertices = std::span<const RhiVertex>(),
                .VertexShader = std::as_bytes(std::span(shaders::kDeferredLightingVertex)),
                .PixelShader = std::as_bytes(std::span(shaders::kSceneColorPixel)),
                .SamplesDepthMap = true,
                .SamplesGBuffer = true,
                .WritesSceneColor = true,
                .VertexEntryPoint = "LightingVertex",
                .PixelEntryPoint = "SceneColorPixel",
            });
            m_sceneColor = std::move(pipeline);
        }
        if (!lighting)
        {
            auto pipeline = std::make_shared<RhiPipeline>();
            pipeline->Initialize(device, RhiPipelineDesc
            {
                .Vertices = std::span<const RhiVertex>(),
                .VertexShader = std::as_bytes(std::span(shaders::kDeferredLightingVertex)),
                .PixelShader = useRayQueries ? std::as_bytes(std::span<const unsigned char>(shaders::kDeferredRayLightingPixel))
                    : std::as_bytes(std::span<const unsigned char>(shaders::kDeferredLightingPixel)),
                .SamplesGBuffer = true,
                .SamplesRayScene = useRayQueries,
                .SamplesRayVisibility = useRayQueries,
                .SamplesDepthHierarchy = !useRayQueries,
                .SamplesSceneColor = !useRayQueries,
                .VertexEntryPoint = "LightingVertex",
                .PixelEntryPoint = useRayQueries ? "RayLightingPixel" : "LightingPixel",
            });
            lighting = std::move(pipeline);
        }

        const auto projection = useDepthMap ? FitLightProjection(worldToLight, minimum, maximum) : LightProjection();
        bool recordHierarchy = !useRayQueries;
        for (const auto& view : views)
        {
            for (const auto& draw : draws)
            {
                RecordGeometry(target, view, draw);
            }
            if (recordHierarchy)
            {
                target.Draw(RhiDrawCommand
                {
                    .Pipeline = m_depthHierarchy,
                    .Constants = {},
                    .ConstantCount = 0,
                    .VertexCount = 3,
                    .Viewport = target.GetDepthHierarchyViewport(),
                });
                recordHierarchy = false;
            }

            RhiDrawConstants constants
            {
            };
            const auto clipToWorld = view.WorldToClip.Inverse();
            WriteMatrix(clipToWorld, std::span(constants).first<16>());

            uint32_t transformIndex = 0;
            if (!useRayQueries)
            {
                RhiDepthMapTransform clipToShadow
                {
                };
                if (useDepthMap)
                {
                    WriteMatrix(clipToWorld * projection.WorldToShadow, clipToShadow);
                }
                transformIndex = target.AddDepthMapTransform(clipToShadow);
            }
            std::copy_n(light.TowardLight.Values.begin(), 3, constants.begin() + 16);
            std::copy_n(light.Radiance.Values.begin(), 3, constants.begin() + 20);
            constants[19] = useRayQueries ? std::tan(kDirectionalLightAngularRadiusRadians)
                : projection.PenumbraTexelsPerDepth[0];
            constants[23] = projection.PenumbraTexelsPerDepth[1];

            if (useRayQueries)
            {
                target.Draw(RhiDrawCommand
                {
                    .Pipeline = m_rayVisibility,
                    .Constants = constants,
                    .ConstantCount = 24,
                    .VertexCount = 3,
                    .Viewport = view.Viewport,
                });
            }

            constants[24] = static_cast<float>(view.Viewport.X);
            constants[25] = static_cast<float>(view.Viewport.Y);
            constants[26] = static_cast<float>(view.Viewport.Width);
            constants[27] = static_cast<float>(view.Viewport.Height);
            std::ranges::copy(view.CameraPosition.Values, constants.begin() + 28);
            if (!useRayQueries)
            {
                target.Draw(RhiDrawCommand
                {
                    .Pipeline = m_sceneColor,
                    .Constants = constants,
                    .ConstantCount = 28,
                    .VertexCount = 3,
                    .Viewport = view.Viewport,
                    .DepthMapTransformIndex = transformIndex,
                });
            }
            target.Draw(RhiDrawCommand
            {
                .Pipeline = lighting,
                .Constants = constants,
                .ConstantCount = 32,
                .VertexCount = 3,
                .Viewport = view.Viewport,
            });
        }

        if (useDepthMap)
        {
            for (const auto& draw : draws)
            {
                RhiDrawConstants constants
                {
                };
                WriteMatrix(draw.LocalToWorld * projection.WorldToShadow, std::span(constants).first<16>());
                target.Draw(RhiDrawCommand
                {
                    .Pipeline = draw.DepthPipeline,
                    .Constants = constants,
                    .ConstantCount = 16,
                    .VertexCount = draw.VertexCount,
                    .Viewport =
                    {
                        .Width = RhiDepthMapPass::kResolution,
                        .Height = RhiDepthMapPass::kResolution,
                    },
                });
            }
        }
    }

    void StaticMeshRenderer::Shutdown() noexcept
    {
        m_meshes.clear();
        m_lighting.reset();
        m_rayLighting.reset();
        m_rayVisibility.reset();
        m_depthHierarchy.reset();
        m_sceneColor.reset();
    }
}
