#pragma once

#include "HeightField.h"
#include "MeshAsset.h"
#include <utility>
#include "DynamicMeshSurface.generated.h"

namespace libe
{
    struct DynamicMeshSection
    {
        MeshGeometry Geometry;
        // Shared IDs describe one smooth vertex across sections, even at a UV seam.
        std::vector<uint32_t> SourceVertexIds;
        // Prefer GPU fan updates when supported. The CPU snapshot is always available.
        bool PreferCompute = true;
    };

    struct DynamicMeshPositionEdit
    {
        uint32_t Vertex;
        Vector3f Position;
    };

    // Immutable, expanded triangle-list pages. Each consumer can independently catch
    // up from its last submitted revision without keeping or draining a delta queue.
    struct DynamicMeshPage
    {
        static constexpr uint32_t kSize = 32;
        uint64_t Revision = 0;
        std::array<Vector3f, kSize> Positions{};
        std::array<Vector3f, kSize> Normals{};
        // Only the first corner of each section-local fan carries a stamp.
        std::array<uint64_t, kSize> FanRevisions{};
        uint32_t SharedFans = 0;
    };

    struct DynamicMeshSnapshot
    {
        std::shared_ptr<const DynamicMeshSection> Source;
        std::vector<std::shared_ptr<const DynamicMeshPage>> Pages;
        uint64_t Revision = 0;
        uint64_t PositionRevision = 0;
        Vector3f Minimum{};
        Vector3f Maximum{};
    };

    struct DynamicMeshState;

#if PLATFORM_WINDOWS && defined(LIBE_NATIVE_GAME_HOST)
#pragma warning(push)
#pragma warning(disable: 4251 4275)
#endif
    class LIBE_GAME_API DynamicMeshUpdate final
    {
    public:
        // Inputs are copied during each call. Edits apply after all replacements.
        void SetPositions(std::span<const DynamicMeshPositionEdit> edits);
        void SetHeights(std::span<const HeightFieldEdit> edits);
        void ReplaceSection(uint32_t section, DynamicMeshSection source);
        // Reject expired/stale transactions. Invalid data throws before publication.
        bool Commit();

    private:
        friend class DynamicMeshSurface;
        explicit DynamicMeshUpdate(const std::shared_ptr<DynamicMeshState>& state);

        struct Edit
        {
            uint32_t Vertex;
            Vector3f Position;
            bool HeightOnly;
        };

        std::weak_ptr<DynamicMeshState> m_state;
        uint64_t m_revision;
        std::vector<Edit> m_edits;
        std::vector<std::pair<uint32_t, std::shared_ptr<const DynamicMeshSection>>> m_replacements;
    };

    // Owner-thread runtime geometry. Create a new surface for a new source ID space.
    LIBECLASS()
    class LIBE_GAME_API DynamicMeshSurface final : public Object
    {
        GENERATED_BODY()

    public:
        explicit DynamicMeshSurface(std::vector<DynamicMeshSection> sections);
        DynamicMeshUpdate BeginUpdate();
        std::shared_ptr<const DynamicMeshSnapshot> GetSection(uint32_t section) const;

    private:
        std::shared_ptr<DynamicMeshState> m_state;
    };
#if PLATFORM_WINDOWS && defined(LIBE_NATIVE_GAME_HOST)
#pragma warning(pop)
#endif
}
