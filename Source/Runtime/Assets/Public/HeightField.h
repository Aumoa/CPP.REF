#pragma once

#include "NativeGameApi.h"
#include "Vector.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace libe
{
    using HeightFieldVertexId = uint32_t;
    using HeightFieldChunkId = uint32_t;
    using HeightFieldTriangle = std::array<HeightFieldVertexId, 3>;

    struct HeightFieldBounds
    {
        Vector2f Min;
        Vector2f Max;
    };

    struct HeightFieldSource
    {
        // X varies fastest. Cells use the diagonal from (x+1,z) to (x,z+1).
        // The projected triangles must form a single, non-overlapping grid.
        uint32_t CellsX;
        uint32_t CellsZ;
        Vector2<double> NominalSize;
        std::span<const Vector3f> Positions;
        std::span<const Vector2f> Uv0 = {};
    };

    struct HeightFieldSettings
    {
        double BaseSpacing;
        double FinestSpacing;
        uint32_t ChunkCells;
    };

    struct HeightFieldPlan
    {
        uint32_t CellsX;
        uint32_t CellsZ;
        uint32_t ChunksX;
        uint32_t ChunksZ;
        uint32_t MaxLevel;
        double FinestNominalSpacing;
        Vector2<double> BaseSpacingXZ;
        std::size_t FullyRefinedBytes;
    };

    enum class HeightFieldError
    {
        InvalidSettings,
        InvalidSource,
        SizeOverflow,
        AllocationFailed,
        InvalidRegion,
        InvalidEdit,
        Unbuilt,
        GeometryPrecision
    };

    struct HeightFieldVertex
    {
        Vector3f Position;
        Vector2f Uv0;
    };

    struct HeightFieldEdit
    {
        HeightFieldVertexId Vertex;
        float Height;
    };

    struct HeightFieldRefinement
    {
        // Selected chunks include chunks already at the requested resolution.
        std::vector<HeightFieldChunkId> SelectedChunks;
        std::vector<HeightFieldChunkId> ChangedChunks;
    };

#if PLATFORM_WINDOWS && defined(LIBE_NATIVE_GAME_HOST)
#pragma warning(push)
#pragma warning(disable: 4251 4275)
#endif
    // CPU geometry in local X/Y/Z coordinates. Serialize access on the owning thread.
    class LIBE_GAME_API HeightField
    {
    public:
        HeightField() noexcept;
        ~HeightField();
        HeightField(HeightField&&) noexcept;
        HeightField& operator=(HeightField&&) noexcept;

        // Plan checks shape and sizes without sampling or allocating geometry.
        static std::expected<HeightFieldPlan, HeightFieldError> Plan(
            HeightFieldSource source, HeightFieldSettings settings) noexcept;
        std::expected<void, HeightFieldError> TryRebuild(
            HeightFieldSource source, HeightFieldSettings settings);

        const HeightFieldPlan* GetPlan() const noexcept;
        bool HasUv0() const noexcept;
        // IDs survive refinement and edits until the next successful rebuild.
        // Borrowed vertex storage can move on any attempt to refine.
        std::span<const HeightFieldVertex> GetVertices() const noexcept;
        std::optional<HeightFieldBounds> GetChunkBounds(HeightFieldChunkId chunk) const noexcept;
        std::vector<HeightFieldTriangle> GetChunkTriangles(HeightFieldChunkId chunk) const;
        std::optional<float> SampleHeight(Vector2f localXZ) const noexcept;

        std::expected<HeightFieldRefinement, HeightFieldError> Refine(
            HeightFieldBounds boundsXZ, double targetSpacing);
        // Each ID may occur once per batch. Returns all chunks affected by the edit.
        std::expected<std::vector<HeightFieldChunkId>, HeightFieldError> ApplyHeights(
            std::span<const HeightFieldEdit> edits);

    private:
        struct State;
        std::unique_ptr<State> m_state;
    };
#if PLATFORM_WINDOWS && defined(LIBE_NATIVE_GAME_HOST)
#pragma warning(pop)
#endif
}
