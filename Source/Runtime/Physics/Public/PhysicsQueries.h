#pragma once

#include "HeightField.h"
#include "NativeGameApi.h"
#include "WeakPtr.h"
#include <cstdint>
#include <optional>
#include <span>

namespace libe
{
    class Actor;
    class Scene;

    struct GroundQuery
    {
        Vector3f Origin;
        float MaxDistance = 0.0f;
        uint32_t CollisionLayers = ~uint32_t{0};
        const Actor* IgnoredActor = nullptr;
    };

    struct GroundHit
    {
        Vector3f Position;
        Vector3f Normal;
        float Distance;
        WeakPtr<Actor> Owner;
    };

    // Query downward along world -Y from Origin. Only available during Play.
    LIBE_GAME_API std::optional<GroundHit> FindGround(Scene& scene, const GroundQuery& query);

    // Refresh the snapshot after editing box colliders or their transforms during a tick.
    // The first query and each simulation update also synchronize the scene.
    LIBE_GAME_API void RefreshPhysicsColliders(Scene& scene);

    // Install or replace static terrain in the actor's local space during Play.
    // Returns false when no running physics backend or the geometry is unavailable.
    // A successful operation is visible to the next query on the owner thread.
    LIBE_GAME_API bool SetHeightFieldCollision(Actor& actor, const HeightField& field,
        uint32_t collisionLayers = 1);

    // Pass the union of Refine.ChangedChunks and ApplyHeights results from the installed field.
    // After a successful HeightField rebuild, call SetHeightFieldCollision again.
    LIBE_GAME_API bool UpdateHeightFieldCollision(Actor& actor, const HeightField& field,
        std::span<const HeightFieldChunkId> changedChunks);

    LIBE_GAME_API void ClearHeightFieldCollision(Actor& actor) noexcept;
}
