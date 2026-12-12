#pragma once

#include "NativeGameApi.h"
#include "MeshAsset.h"
#include "Vector.h"
#include <cstdint>
#include <memory>
#include <span>
#include <vector>
#include "StaticMesh.generated.h"

namespace libe
{
    using StaticMeshData = MeshGeometry;

#if PLATFORM_WINDOWS && defined(LIBE_NATIVE_GAME_HOST)
#pragma warning(push)
#pragma warning(disable: 4251 4275)
#endif
    LIBECLASS()
    class LIBE_GAME_API StaticMesh final : public MeshAsset
    {
        GENERATED_BODY()

    public:
        // Indices describe a nonempty, counterclockwise triangle list.
        // Optional channels are empty or contain one value per position. Colors are linear RGBA.
        explicit StaticMesh(StaticMeshData data, std::string guid = {});

        // These views borrow the immutable mesh data for the lifetime of this asset.
        std::span<const Vector3f> GetPositions() const noexcept;
        std::span<const uint32_t> GetIndices() const noexcept;
        std::span<const Vector3f> GetNormals() const noexcept;
        std::span<const Vector2f> GetUv0() const noexcept;
        std::span<const Vector4f> GetColors0() const noexcept;
        const std::shared_ptr<const StaticMeshData>& GetData() const noexcept;

    private:
        std::shared_ptr<const StaticMeshData> m_data;
    };
#if PLATFORM_WINDOWS && defined(LIBE_NATIVE_GAME_HOST)
#pragma warning(pop)
#endif
}
