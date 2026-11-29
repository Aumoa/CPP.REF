#include "StaticMesh.h"

#include <stdexcept>
#include <utility>

namespace libe
{
    StaticMesh::StaticMesh(StaticMeshData data, std::string guid)
        : MeshAsset(std::move(guid))
        , m_data(std::make_shared<const StaticMeshData>(std::move(data)))
    {
        const auto vertexCount = m_data->Positions.size();
        if (vertexCount == 0 || m_data->Indices.empty() || m_data->Indices.size() % 3 != 0)
        {
            throw std::invalid_argument("A static mesh requires vertices and complete indexed triangles.");
        }

        const auto matchesPositions = [vertexCount](std::size_t count)
        {
            return count == 0 || count == vertexCount;
        };
        if (!matchesPositions(m_data->Normals.size()) || !matchesPositions(m_data->Uv0.size()) ||
            !matchesPositions(m_data->Colors0.size()))
        {
            throw std::invalid_argument("A static mesh channel must be empty or have one value per position.");
        }

        for (const uint32_t index : m_data->Indices)
        {
            if (index >= vertexCount)
            {
                throw std::invalid_argument("A static mesh index is outside its vertex array.");
            }
        }
    }

    std::span<const Vector3f> StaticMesh::GetPositions() const noexcept
    {
        return m_data->Positions;
    }

    std::span<const uint32_t> StaticMesh::GetIndices() const noexcept
    {
        return m_data->Indices;
    }

    std::span<const Vector3f> StaticMesh::GetNormals() const noexcept
    {
        return m_data->Normals;
    }

    std::span<const Vector2f> StaticMesh::GetUv0() const noexcept
    {
        return m_data->Uv0;
    }

    std::span<const Vector4f> StaticMesh::GetColors0() const noexcept
    {
        return m_data->Colors0;
    }

    const std::shared_ptr<const StaticMeshData>& StaticMesh::GetData() const noexcept
    {
        return m_data;
    }
}
