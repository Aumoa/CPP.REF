#include "StaticMeshRenderer.h"
#include "PlatformDefines.h"
#include "RhiSwapchain.h"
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

    void StaticMeshRenderer::Record(RhiDevice& device, RhiSwapchain& target, const RhiViewport& viewport,
        const StaticMeshAsset& mesh, const Matrix4x4f& localToClip)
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

            // Expand triangles once for the current RHI's immutable position/color input.
            std::vector<RhiVertex> vertices;
            vertices.reserve(indices.size());
            for (const auto index : indices)
            {
                const auto& vertex = source[index];
                const float shade = 0.65f + 0.35f * Vector3f::Dot(vertex.Normal, Vector3f(0.4f, 0.75f, 0.5f));
                vertices.push_back(
                {
                    .Position = vertex.Position.Values,
                    .Color =
                    {
                        0.72f * shade, 0.22f * shade, 0.055f * shade,
                    },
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
            });
            found = m_meshes.emplace(identity, MeshEntry
            {
                .Mesh = mesh.AsRef(),
                .Pipeline = std::move(pipeline),
                .VertexCount = static_cast<uint32_t>(vertices.size()),
            }).first;
        }

        std::array<float, 16> rows;
        for (std::size_t row = 0; row < 4; ++row)
        {
            std::copy_n(localToClip[row].Values.begin(), 4, rows.begin() + row * 4);
        }
        target.Draw(RhiDrawCommand
        {
            .Pipeline = found->second.Pipeline,
            .Constants = rows,
            .ConstantCount = 16,
            .VertexCount = found->second.VertexCount,
            .Viewport = viewport,
        });
    }

    void StaticMeshRenderer::Shutdown() noexcept
    {
        m_meshes.clear();
    }
}
