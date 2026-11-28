#pragma once

#include "MeshAsset.h"
#include "Vector.h"
#include <cstdint>
#include <span>
#include <vector>
#include "StaticMeshAsset.generated.h"

namespace libe
{
    struct StaticMeshVertex
    {
        Vector3f Position;
        Vector3f Normal;
        Vector2f Uv;
    };

    LIBECLASS()
    class StaticMeshAsset final : public MeshAsset
    {
        GENERATED_BODY()

    public:
        // Indices describe a nonempty, counterclockwise triangle list.
        StaticMeshAsset(std::vector<StaticMeshVertex> vertices, std::vector<uint32_t> indices, std::string guid = {});

        // These views borrow the immutable mesh data for the lifetime of this asset.
        std::span<const StaticMeshVertex> GetVertices() const noexcept;
        std::span<const uint32_t> GetIndices() const noexcept;

    private:
        std::vector<StaticMeshVertex> m_vertices;
        std::vector<uint32_t> m_indices;
    };
}
