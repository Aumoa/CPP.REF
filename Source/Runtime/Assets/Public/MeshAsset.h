#pragma once

#include "NativeGameApi.h"
#include "Asset.h"
#include "Vector.h"
#include <cstdint>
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

    LIBE_BEGIN_HOST_API
    LIBECLASS()
    class ASSETS_API MeshAsset : public Asset
    {
        GENERATED_BODY()

    protected:
        using Asset::Asset;
    };
    LIBE_END_HOST_API
}
