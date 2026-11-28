#include "StaticMeshAsset.h"

#include <stdexcept>
#include <utility>

namespace libe
{
    StaticMeshAsset::StaticMeshAsset(std::vector<StaticMeshVertex> vertices, std::vector<uint32_t> indices, std::string guid)
        : MeshAsset(std::move(guid))
        , m_vertices(std::move(vertices))
        , m_indices(std::move(indices))
    {
        if (m_vertices.empty() || m_indices.empty() || m_indices.size() % 3 != 0)
        {
            throw std::invalid_argument("A static mesh requires vertices and complete indexed triangles.");
        }

        for (const uint32_t index : m_indices)
        {
            if (index >= m_vertices.size())
            {
                throw std::invalid_argument("A static mesh index is outside its vertex array.");
            }
        }
    }

    std::span<const StaticMeshVertex> StaticMeshAsset::GetVertices() const noexcept
    {
        return m_vertices;
    }

    std::span<const uint32_t> StaticMeshAsset::GetIndices() const noexcept
    {
        return m_indices;
    }
}
