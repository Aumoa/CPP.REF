#pragma once

#include "Asset.h"
#include "Vector.h"
#include <cstdint>
#include <memory>
#include <vector>
#include "MeshAsset.generated.h"

namespace libe
{
    // Indexed triangles and their ordinary vertex channels, independent of the owning asset type.
    struct MeshGeometry
    {
        std::vector<Vector3f> Positions;
        std::vector<uint32_t> Indices;
        std::vector<Vector3f> Normals = {};
        std::vector<Vector2f> Uv0 = {};
        std::vector<Vector4f> Colors0 = {};
    };

    // A per-instance source survives successive poses and carries the immutable topology.
    struct MeshDeformationSource
    {
        std::shared_ptr<const MeshGeometry> BindGeometry;
    };

    struct MeshDeformation
    {
        std::vector<Vector3f> Positions;
        std::vector<Vector3f> Normals;
        uint64_t Revision = 0;
    };

    LIBECLASS()
    class MeshAsset : public Asset
    {
        GENERATED_BODY()

    protected:
        using Asset::Asset;
    };
}
