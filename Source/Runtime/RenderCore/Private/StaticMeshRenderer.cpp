#include "StaticMeshRenderer.h"
#include "PlatformDefines.h"
#include "RhiFrame.h"
#if PLATFORM_MACOS
#include "StaticMeshLibrary.h"
#else
#include "StaticMeshVertex.h"
#include "StaticMeshPixel.h"
#endif

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace libe
{
    void StaticMeshRenderer::RemoveExpiredMeshes()
    {
        std::erase_if(m_meshes, [](const auto& entry)
        {
            return entry.second.Mesh.IsExpired();
        });
    }

    void StaticMeshRenderer::Record(RhiDevice& device, RhiFrame& target, const RhiViewport& viewport,
        const StaticMeshAsset& mesh, const Transformf& transform, const Matrix4x4f& localToClip,
        const DirectionalLight& light)
    {
        const auto* identity = mesh.GetReferencer();
        auto found = m_meshes.find(identity);
        if (found == m_meshes.end())
        {
            const auto source = mesh.GetVertices();
            const auto indices = mesh.GetIndices();
            if (indices.size() > std::numeric_limits<uint32_t>::max())
            {
                throw std::length_error("Static mesh exceeds the draw vertex limit.");
            }

            // Expand triangles once for the current RHI's immutable vertex input.
            std::vector<RhiVertex> vertices;
            vertices.reserve(indices.size());
            for (const auto index : indices)
            {
                const auto& vertex = source[index];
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
            });
            found = m_meshes.emplace(identity, MeshEntry
            {
                .Mesh = mesh.AsRef(),
                .Pipeline = std::move(pipeline),
                .VertexCount = static_cast<uint32_t>(vertices.size()),
            }).first;
        }

        // The shared factor keeps reciprocals finite for tiny scales and cancels when normalizing.
        float scaleFactor = 1.0f;
        for (const auto scale : transform.Scale.Values)
        {
            if (scale != 0.0f)
            {
                scaleFactor = std::min(scaleFactor, std::abs(scale));
            }
        }
        const auto rotation = transform.Rotation.Normalized();
        RhiDrawConstants constants
        {
        };
        for (std::size_t row = 0; row < 4; ++row)
        {
            std::copy_n(localToClip[row].Values.begin(), 4, constants.begin() + row * 4);
        }
        for (std::size_t axis = 0; axis < 3; ++axis)
        {
            constants[16 + axis] = rotation.Imaginary[axis];
            const auto scale = transform.Scale[axis];
            constants[20 + axis] = scale != 0.0f ? scaleFactor / scale : 0.0f;
            constants[24 + axis] = light.TowardLight[axis];
            constants[28 + axis] = light.Radiance[axis];
        }
        constants[19] = rotation.W;

        target.Draw(RhiDrawCommand
        {
            .Pipeline = found->second.Pipeline,
            .Constants = constants,
            .ConstantCount = static_cast<uint32_t>(constants.size()),
            .VertexCount = found->second.VertexCount,
            .Viewport = viewport,
        });
    }

    void StaticMeshRenderer::Shutdown() noexcept
    {
        m_meshes.clear();
    }
}
