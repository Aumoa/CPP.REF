#include "StaticMeshRenderer.h"
#include "PlatformDefines.h"
#include "RhiFrame.h"
#if PLATFORM_MACOS
#include "StaticMeshLibrary.h"
#else
#include "StaticMeshVertex.h"
#include "StaticMeshPixel.h"
#include "StaticMeshDepthVertex.h"
#endif

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace libe
{
    namespace
    {
        constexpr float kDirectionalLightAngularRadiusRadians = 0.05235988f; // Three degrees.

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

        void RecordLitMesh(RhiFrame& target, const RhiViewport& viewport, const MeshDraw& draw,
            const Matrix4x4f& worldToClip, const DirectionalLight& light, const Vector2f& penumbraTexelsPerDepth,
            uint32_t depthMapTransformIndex)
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
            WriteMatrix(draw.LocalToWorld * worldToClip, std::span(constants).first<16>());
            for (std::size_t axis = 0; axis < 3; ++axis)
            {
                constants[16 + axis] = rotation.Imaginary[axis];
                const auto scale = draw.Transform.Scale[axis];
                constants[20 + axis] = scale != 0.0f ? scaleFactor / scale : 0.0f;
                constants[24 + axis] = light.TowardLight[axis];
                constants[28 + axis] = light.Radiance[axis];
            }
            constants[19] = rotation.W;
            // The last lanes of InverseScale and TowardLight hold the horizontal and vertical spread.
            constants[23] = penumbraTexelsPerDepth[0];
            constants[27] = penumbraTexelsPerDepth[1];

            target.Draw(RhiDrawCommand
            {
                .Pipeline = draw.Pipeline,
                .Constants = constants,
                .ConstantCount = static_cast<uint32_t>(constants.size()),
                .VertexCount = draw.VertexCount,
                .Viewport = viewport,
                .DepthMapTransformIndex = depthMapTransformIndex,
            });
        }
    }

    void StaticMeshRenderer::RemoveExpiredMeshes()
    {
        std::erase_if(m_meshes, [](const auto& entry)
        {
            return entry.second.Mesh.IsExpired();
        });
    }

    const StaticMeshRenderer::MeshEntry& StaticMeshRenderer::GetMesh(RhiDevice& device, const StaticMeshAsset& mesh)
    {
        const auto* identity = mesh.GetReferencer();
        if (const auto found = m_meshes.find(identity); found != m_meshes.end())
        {
            return found->second;
        }

        const auto source = mesh.GetVertices();
        const auto indices = mesh.GetIndices();
        if (indices.size() > std::numeric_limits<uint32_t>::max())
        {
            throw std::length_error("Static mesh exceeds the draw vertex limit.");
        }

        // Expand triangles once for the current RHI's immutable vertex input.
        auto minimum = source[indices.front()].Position;
        auto maximum = minimum;
        std::vector<RhiVertex> vertices;
        vertices.reserve(indices.size());
        for (const auto index : indices)
        {
            const auto& vertex = source[index];
            for (std::size_t axis = 0; axis < 3; ++axis)
            {
                minimum[axis] = std::min(minimum[axis], vertex.Position[axis]);
                maximum[axis] = std::max(maximum[axis], vertex.Position[axis]);
            }
            vertices.push_back(
            {
                .Position = vertex.Position.Values,
                .Color =
                {
                    0.72f, 0.22f, 0.055f,
                },
                .Normal = vertex.Normal.Values,
            });
        }

        auto pipeline = std::make_shared<RhiPipeline>();
        pipeline->Initialize(device, RhiPipelineDesc
        {
            .Vertices = vertices,
#if PLATFORM_MACOS
            .VertexShader = std::as_bytes(std::span(shaders::kStaticMeshLibrary)),
            .PixelShader = std::as_bytes(std::span(shaders::kStaticMeshLibrary)),
#else
            .VertexShader = std::as_bytes(std::span(shaders::kStaticMeshVertex)),
            .PixelShader = std::as_bytes(std::span(shaders::kStaticMeshPixel)),
#endif
            .DepthTest = true,
            .UsesVertexNormal = true,
            .SamplesDepthMap = true,
        });
        auto depthPipeline = std::make_shared<RhiPipeline>();
        depthPipeline->Initialize(device, RhiPipelineDesc
        {
            .Vertices = vertices,
#if PLATFORM_MACOS
            .VertexShader = std::as_bytes(std::span(shaders::kStaticMeshLibrary)),
#else
            .VertexShader = std::as_bytes(std::span(shaders::kStaticMeshDepthVertex)),
#endif
            .PixelShader = std::span<const std::byte>(),
            .DepthTest = true,
            .DepthOnly = true,
            .VertexEntryPoint = "DepthVertex",
        });

        return m_meshes.emplace(identity, MeshEntry
        {
            .Mesh = mesh.AsRef(),
            .Pipeline = std::move(pipeline),
            .DepthPipeline = std::move(depthPipeline),
            .BoundsMin = minimum,
            .BoundsMax = maximum,
            .VertexCount = static_cast<uint32_t>(vertices.size()),
        }).first->second;
    }

    void StaticMeshRenderer::Record(RhiDevice& device, RhiFrame& target, std::span<const StaticMeshView> views,
        std::span<const StaticMeshInstance> instances, const DirectionalLight& light)
    {
        if (instances.empty() || views.empty())
        {
            return;
        }

        const bool castsShadows = std::ranges::any_of(light.Radiance.Values, [](float channel)
        {
            return channel > 0.0f;
        });
        const auto worldToLight = castsShadows ? MakeLightBasis(light.TowardLight) : Matrix4x4f::Identity();
        Vector3f minimum(std::numeric_limits<float>::infinity());
        Vector3f maximum(-std::numeric_limits<float>::infinity());
        std::vector<MeshDraw> draws;
        draws.reserve(instances.size());
        for (const auto& instance : instances)
        {
            const auto& mesh = GetMesh(device, *instance.Mesh);
            const auto localToWorld = instance.Transform.GetMatrix();
            if (castsShadows)
            {
                ExtendLightBounds(localToWorld * worldToLight, mesh.BoundsMin, mesh.BoundsMax, minimum, maximum);
            }
            draws.push_back(MeshDraw
            {
                .LocalToWorld = localToWorld,
                .Transform = instance.Transform,
                .Pipeline = mesh.Pipeline,
                .DepthPipeline = mesh.DepthPipeline,
                .VertexCount = mesh.VertexCount,
            });
        }

        const auto projection = castsShadows ? FitLightProjection(worldToLight, minimum, maximum) : LightProjection();
        for (const auto& view : views)
        {
            RhiDepthMapTransform clipToShadow
            {
            };
            if (castsShadows)
            {
                WriteMatrix(view.WorldToClip.Inverse() * projection.WorldToShadow, clipToShadow);
            }
            const auto transformIndex = target.AddDepthMapTransform(clipToShadow);
            for (const auto& draw : draws)
            {
                RecordLitMesh(target, view.Viewport, draw, view.WorldToClip, light, projection.PenumbraTexelsPerDepth,
                    transformIndex);
            }
        }

        if (castsShadows)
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
    }
}
