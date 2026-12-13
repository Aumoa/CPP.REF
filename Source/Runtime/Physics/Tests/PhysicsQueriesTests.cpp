#include "BoxColliderComponent.h"
#include "PhysicsQueries.h"
#include "Scene.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

namespace
{
    using namespace libe;

    constexpr uint32_t kBoxLayer = 1u << 2;
    constexpr uint32_t kUpperLayer = 1u << 3;
    constexpr uint32_t kTerrainLayer = 1u << 4;

    void Require(bool condition, const char* message)
    {
        if (!condition)
        {
            throw std::runtime_error(message);
        }
    }

    bool Near(float value, float expected)
    {
        return std::abs(value - expected) < 0.002f;
    }

    SharedRef<Actor> AddBox(Scene& scene, Vector3f center, Vector3f fullSize, uint32_t layers)
    {
        auto actor = scene.CreateActor();
        actor->GetTransform().Position = center;
        const auto collider = actor->AddComponent<BoxColliderComponent>();
        collider->SetSize(fullSize);
        collider->SetCollisionLayers(layers);
        return actor;
    }

    class QueryLifecycleActor final : public Actor
    {
    public:
        virtual void BeginPlay() override
        {
            SawGroundAtBegin = FindGround(*GetScene(), GroundQuery
            {
                .Origin = Vector3f(0.0f, 1.0f, 0.0f),
                .MaxDistance = 3.0f,
                .CollisionLayers = kBoxLayer,
            }).has_value();
            if (FailStart)
            {
                throw std::logic_error("Physics query play-start probe");
            }
        }

        virtual void EndPlay() override
        {
            SawGroundAtEnd = FindGround(*GetScene(), GroundQuery
            {
                .Origin = Vector3f(0.0f, 1.0f, 0.0f),
                .MaxDistance = 3.0f,
                .CollisionLayers = kBoxLayer,
            }).has_value();
        }

        bool FailStart = false;
        bool SawGroundAtBegin = false;
        bool SawGroundAtEnd = true;
    };
}

void VerifyPhysicsQueries()
{
    using namespace libe;
    const auto scene = MakeShared<Scene>();
    const auto floor = AddBox(*scene, Vector3f(0.0f, -0.5f, 0.0f), Vector3f(8.0f, 1.0f, 8.0f), kBoxLayer);
    const auto upper = AddBox(*scene, Vector3f(0.0f, 2.0f, 0.0f), Vector3f(4.0f, 0.5f, 4.0f), kUpperLayer);
    const auto lifecycle = scene->CreateActor<QueryLifecycleActor>();
    const auto terrain = scene->CreateActor();
    terrain->GetTransform().Position = Vector3f(10.0f, 0.0f, 0.0f);

    GroundQuery query
    {
        .Origin = Vector3f(0.0f, 3.0f, 0.0f),
        .MaxDistance = 6.0f,
    };
    Require(!FindGround(*scene, query), "Physics query: the edit scene exposes a play backend.");

    lifecycle->FailStart = true;
    bool startFailed = false;
    try
    {
        scene->BeginPlay();
    }
    catch (const std::logic_error&)
    {
        startFailed = true;
        scene->EndPlay();
    }
    Require(startFailed && lifecycle->SawGroundAtBegin && !lifecycle->SawGroundAtEnd && !FindGround(*scene, query),
        "Physics query: a failed start or its cleanup left the wrong backend available.");

    lifecycle->FailStart = false;
    lifecycle->SawGroundAtBegin = false;
    scene->BeginPlay();
    Require(lifecycle->SawGroundAtBegin, "Physics query: no ground during the next BeginPlay callback.");
    const auto upperHit = FindGround(*scene, query);
    Require(upperHit && upperHit->Owner.Lock() == upper && Near(upperHit->Position[1], 2.25f) &&
        Near(upperHit->Normal[1], 1.0f) && Near(upperHit->Distance, 0.75f),
        "Physics query: nearest surface position, normal, distance or identity differs.");

    query.Origin[1] = 2.0f;
    const auto lowerHit = FindGround(*scene, query);
    Require(lowerHit && lowerHit->Owner.Lock() == floor && Near(lowerHit->Position[1], 0.0f),
        "Physics query: a top surface above the ray origin hid the floor.");

    query.Origin[1] = 3.0f;
    query.CollisionLayers = kBoxLayer;
    Require(FindGround(*scene, query)->Owner.Lock() == floor, "Physics query: layer mask did not exclude the upper box.");
    query.IgnoredActor = floor.Get();
    Require(!FindGround(*scene, query), "Physics query: the ignored actor blocked its own probe.");
    query.IgnoredActor = nullptr;
    query.MaxDistance = 0.3f;
    Require(!FindGround(*scene, query), "Physics query: the ray exceeded its allowed range.");
    query.MaxDistance = 6.0f;
    floor->GetTransform().Position[1] = -0.9f;
    RefreshPhysicsColliders(*scene);
    Require(Near(FindGround(*scene, query)->Position[1], -0.4f),
        "Physics query: an explicit refresh did not publish the moved box.");

    const std::array points
    {
        Vector3f(0.0f, 0.0f, 0.0f), Vector3f(1.0f, 0.0f, 0.0f), Vector3f(2.0f, 0.0f, 0.0f),
        Vector3f(0.0f, 0.0f, 1.0f), Vector3f(1.0f, 0.0f, 1.0f), Vector3f(2.0f, 0.0f, 1.0f),
    };
    HeightField field;
    Require(field.TryRebuild(HeightFieldSource
    {
        .CellsX = 2,
        .CellsZ = 1,
        .NominalSize = Vector2<double>(2.0, 1.0),
        .Positions = points,
    }, HeightFieldSettings
    {
        .BaseSpacing = 1.0,
        .FinestSpacing = 0.25,
        .ChunkCells = 1,
    }).has_value(), "Physics query: could not build the terrain test field.");
    Require(SetHeightFieldCollision(*terrain, field, kTerrainLayer),
        "Physics query: could not install collision for the terrain test field.");

    query.Origin = Vector3f(10.25f, 1.0f, 0.25f);
    query.CollisionLayers = kTerrainLayer;
    const auto original = FindGround(*scene, query);
    Require(original && original->Owner.Lock() == terrain && Near(original->Position[1], 0.0f),
        "Physics query: the translated terrain was not visible immediately.");

    const auto refined = field.Refine(HeightFieldBounds
    {
        .Min = Vector2f(0.1f, 0.1f),
        .Max = Vector2f(0.4f, 0.4f),
    }, 0.25);
    Require(refined && !refined->ChangedChunks.empty(), "Physics query: expected local topology changes.");
    std::vector<HeightFieldEdit> edits;
    const auto vertices = field.GetVertices();
    for (HeightFieldVertexId index = 0; index < vertices.size(); ++index)
    {
        if (vertices[index].Position[0] < 0.51f)
        {
            edits.push_back(HeightFieldEdit
            {
                .Vertex = index,
                .Height = -0.2f,
            });
        }
    }
    const auto dug = field.ApplyHeights(edits);
    Require(dug && !dug->empty(), "Physics query: expected one or more changed terrain chunks.");

    auto dirty = refined->ChangedChunks;
    dirty.insert(dirty.end(), dug->begin(), dug->end());
    dirty.push_back(9999);
    Require(!UpdateHeightFieldCollision(*terrain, field, dirty) &&
        Near(FindGround(*scene, query)->Position[1], 0.0f),
        "Physics query: a failed terrain batch partially replaced the old geometry.");
    dirty.pop_back();
    Require(UpdateHeightFieldCollision(*terrain, field, dirty), "Physics query: dirty terrain batch failed.");
    const auto lowered = FindGround(*scene, query);
    Require(lowered && Near(lowered->Position[1], -0.2f) && Near(lowered->Normal[1], 1.0f),
        "Physics query: the successful terrain batch did not expose the lowered surface.");

    const auto snapped = MoveCapsule(*scene, CapsuleMove
    {
        .Feet = Vector3f(10.25f, 0.0f, 0.25f),
        .Radius = 0.06f,
        .Height = 0.4f,
        .GroundSnapDistance = 0.3f,
        .CollisionLayers = kTerrainLayer,
    });
    Require(Near(snapped.Feet[1], -0.2f), "Physics capsule: ground snap used an old terrain shape.");

    for (auto& edit : edits)
    {
        edit.Height = -0.175f;
    }
    const auto raised = field.ApplyHeights(edits);
    Require(raised && UpdateHeightFieldCollision(*terrain, field, *raised),
        "Physics character: could not raise the ground under the capsule.");
    CapsuleMove recovery
    {
        .Feet = snapped.Feet,
        .Radius = 0.06f,
        .Height = 0.4f,
        .GroundSnapDistance = 0.3f,
        .CollisionLayers = kTerrainLayer,
    };
    const auto still = MoveGroundedCharacter(*scene, recovery, 0.05f);
    Require(still.StartedOverlapping && still.RecoveredOverlap && !still.UnresolvedOverlap && still.Grounded &&
        Near(still.Feet[1], -0.175f) && Near(still.AppliedDisplacement[1], 0.025f),
        "Physics character: an idle capsule could not recover after terrain was raised.");
    recovery.Displacement[2] = -0.03f;
    const auto retreat = MoveGroundedCharacter(*scene, recovery, 0.05f);
    Require(retreat.RecoveredOverlap && retreat.Grounded && Near(retreat.AppliedDisplacement[2], -0.03f),
        "Physics character: initial terrain overlap swallowed the first retreat.");
    query.Origin[0] = 11.75f;
    Require(Near(FindGround(*scene, query)->Position[1], 0.0f), "Physics query: the unaffected terrain changed.");
    terrain->SetActive(false);
    Require(!FindGround(*scene, query), "Physics query: inactive terrain still blocks queries.");
    terrain->SetActive(true);
    ClearHeightFieldCollision(*terrain);
    Require(!FindGround(*scene, query), "Physics query: cleared terrain still blocks queries.");

    scene->EndPlay();
    Require(!lifecycle->SawGroundAtEnd && !FindGround(*scene, query),
        "Physics query: end play exposed the old collision world.");
}

void VerifyCapsuleMovement()
{
    using namespace libe;
    const auto scene = MakeShared<Scene>();
    AddBox(*scene, Vector3f(0.0f, -0.5f, 0.0f), Vector3f(30.0f, 1.0f, 24.0f), kBoxLayer);
    AddBox(*scene, Vector3f(0.6f, 0.15f, 0.0f), Vector3f(1.2f, 0.3f, 1.5f), kUpperLayer);
    AddBox(*scene, Vector3f(0.6f, 0.15f, 3.0f), Vector3f(1.2f, 0.3f, 1.5f), kUpperLayer);
    AddBox(*scene, Vector3f(0.6f, 1.47f, 3.0f), Vector3f(1.2f, 0.20f, 1.5f), kUpperLayer);
    AddBox(*scene, Vector3f(0.6f, 0.175f, -3.0f), Vector3f(1.2f, 0.35f, 1.5f), kUpperLayer);
    AddBox(*scene, Vector3f(2.0f, 1.0f, 7.0f), Vector3f(0.04f, 2.0f, 4.0f), kUpperLayer);

    AddBox(*scene, Vector3f(0.6f, 0.015f, -5.0f), Vector3f(1.2f, 0.03f, 1.0f), kUpperLayer);

    const auto slope = scene->CreateActor();
    slope->GetTransform().Position = Vector3f(0.0f, 0.0f, -7.0f);
    std::array ramp
    {
        Vector3f(0.0f, 0.0f, 0.0f), Vector3f(1.0f, 1.7f, 0.0f),
        Vector3f(0.0f, 0.0f, 1.0f), Vector3f(1.0f, 1.7f, 1.0f),
    };
    HeightField rampField;
    Require(rampField.TryRebuild(HeightFieldSource
    {
        .CellsX = 1,
        .CellsZ = 1,
        .NominalSize = Vector2<double>(1.0, 1.0),
        .Positions = ramp,
    }, HeightFieldSettings
    {
        .BaseSpacing = 1.0,
        .FinestSpacing = 1.0,
        .ChunkCells = 1,
    }).has_value(), "Physics capsule: could not build the slope fixture.");
    scene->BeginPlay();
    Require(SetHeightFieldCollision(*slope, rampField, kTerrainLayer), "Physics capsule: could not register the slope.");

    CapsuleMove request
    {
        .Feet = Vector3f(-0.5f, 0.0f, 0.0f),
        .Displacement = Vector3f(0.04f, 0.0f, 0.0f),
        .Radius = 0.18f,
        .Height = 1.25f,
        .MaxStepHeight = 0.34f,
        .GroundSnapDistance = 0.34f,
        .CollisionLayers = kBoxLayer | kUpperLayer | kTerrainLayer,
    };
    const auto walk = [&](int frames)
    {
        for (int frame = 0; frame < frames; ++frame)
        {
            const auto moved = MoveCapsule(*scene, request);
            Require(!moved.StartedOverlapping, "Physics capsule: walking produced an overlapping pose.");
            request.Feet = moved.Feet;
        }
    };
    walk(32);
    Require(request.Feet[0] > 0.5f && Near(request.Feet[1], 0.3f),
        "Physics capsule: small horizontal moves did not climb the allowed step.");
    walk(34);
    Require(request.Feet[0] > 1.5f && Near(request.Feet[1], 0.0f),
        "Physics capsule: walking off the step did not find the lower floor.");

    request.Feet = Vector3f(-0.5f, 0.0f, 3.0f);
    walk(32);
    Require(request.Feet[0] < 0.0f && Near(request.Feet[1], 0.0f),
        "Physics capsule: a step was allowed without standing height above it.");
    request.Feet = Vector3f(-0.5f, 0.0f, -3.0f);
    walk(32);
    Require(request.Feet[0] < 0.0f && Near(request.Feet[1], 0.0f),
        "Physics capsule: a step higher than the limit was climbed.");
    request.Feet = Vector3f(-0.5f, 0.0f, -6.5f);
    walk(32);
    Require(request.Feet[0] < 0.1f && Near(request.Feet[1], 0.0f),
        "Physics capsule: a slope steeper than the limit was climbed.");

    request.Feet = Vector3f(-0.5f, 0.0f, -5.0f);
    request.MaxStepHeight = 0.015f;
    walk(32);
    Require(request.Feet[0] < 0.0f && Near(request.Feet[1], 0.0f),
        "Physics capsule: the rounded foot climbed a ledge above a small step limit.");

    request.Feet = Vector3f(0.0f, 0.0f, 6.0f);
    request.Displacement = Vector3f(8.0f, 0.0f, 1.6f);
    const auto slide = MoveCapsule(*scene, request);
    Require(slide.WasBlocked && !slide.StartedOverlapping && slide.Feet[0] > 1.77f && slide.Feet[0] < 1.82f &&
        slide.Feet[2] > 7.55f, "Physics capsule: a fast oblique sweep tunneled through the thin wall or lost its slide.");

    request.Feet = Vector3f(2.0f, 0.0f, 7.0f);
    const auto overlap = MoveCapsule(*scene, request);
    Require(overlap.StartedOverlapping && overlap.WasBlocked && overlap.Feet == request.Feet,
        "Physics capsule: an initial intersection was not reported at the starting pose.");

    ramp[1][1] = 0.55f;
    ramp[3][1] = 0.55f;
    Require(rampField.TryRebuild(HeightFieldSource
    {
        .CellsX = 1,
        .CellsZ = 1,
        .NominalSize = Vector2<double>(1.0, 1.0),
        .Positions = ramp,
    }, HeightFieldSettings
    {
        .BaseSpacing = 1.0,
        .FinestSpacing = 1.0,
        .ChunkCells = 1,
    }).has_value() && SetHeightFieldCollision(*slope, rampField, kTerrainLayer),
        "Physics capsule: could not replace the steep slope with a walkable ramp.");
    request.Feet = Vector3f(-0.5f, 0.0f, -6.5f);
    request.Displacement = Vector3f(0.04f, 0.0f, 0.0f);
    request.MaxStepHeight = 0.0f;
    walk(35);
    Require(request.Feet[0] > 0.55f && request.Feet[1] > 0.3f,
        "Physics capsule: walking up a gentle slope depended on enabling step-up.");

    const auto longSlope = scene->CreateActor();
    longSlope->GetTransform().Position = Vector3f(8.0f, 0.0f, 0.0f);
    std::array<Vector3f, 14> ridge;
    for (int z = 0; z <= 1; ++z)
    {
        for (int x = 0; x <= 6; ++x)
        {
            const float height = 0.4f * static_cast<float>(std::min(x, 6 - x));
            ridge[z * 7 + x] = Vector3f(static_cast<float>(x), height, static_cast<float>(z));
        }
    }
    Require(rampField.TryRebuild(HeightFieldSource
    {
        .CellsX = 6,
        .CellsZ = 1,
        .NominalSize = Vector2<double>(6.0, 1.0),
        .Positions = ridge,
    }, HeightFieldSettings
    {
        .BaseSpacing = 1.0,
        .FinestSpacing = 1.0,
        .ChunkCells = 1,
    }).has_value() && SetHeightFieldCollision(*longSlope, rampField, kTerrainLayer),
        "Physics character: could not install the walkable ridge fixture.");

    AddBox(*scene, Vector3f(0.0f, 1.0f, 8.50f), Vector3f(4.0f, 2.0f, 0.04f), kUpperLayer);
    RefreshPhysicsColliders(*scene);

    constexpr float kRecoveryDistance = 0.06f;
    const auto move = [&]
    {
        const auto result = MoveGroundedCharacter(*scene, request, kRecoveryDistance);
        auto verify = request;
        verify.Feet = result.Feet;
        verify.Displacement = {};
        verify.GroundSnapDistance = 0.0f;
        Require(!result.StartedOverlapping && !MoveCapsule(*scene, verify).StartedOverlapping,
            "Physics character: a clear start produced an overlapping pose.");
        request.Feet = result.Feet;
        return result;
    };
    const auto walkFor = [&](int hz, float seconds, Vector3f speed)
    {
        constexpr std::array kIntervals{1.0f / 30.0f, 1.0f / 120.0f, 1.0f / 60.0f};
        for (size_t frame = 0; seconds > 1.0e-5f; ++frame)
        {
            const float dt = std::min(seconds, hz > 0 ? 1.0f / hz : kIntervals[frame % kIntervals.size()]);
            request.Displacement = speed * dt;
            const auto result = move();
            Require(result.Grounded && result.GroundNormal[1] >= 0.7f,
                "Physics character: lost ground contact on a supported path.");
            seconds -= dt;
        }
    };

    for (int hz : {30, 60, 120, 144, 0})
    {
        request.Feet = Vector3f(8.5f, 0.4f, 0.5f);
        request.Displacement = {};
        Require(move().Grounded, "Physics character: initial ridge snap missed its floor.");
        walkFor(hz, 4.0f, Vector3f(0.9f, 0.0f, 0.0f));
        Require(Near(request.Feet[0], 12.1f) && request.Feet[1] > 0.75f && request.Feet[1] < 0.80f,
            "Physics character: uphill or downhill motion across chunks lost stride.");
        walkFor(hz, 4.0f, Vector3f(-0.9f, 0.0f, 0.0f));
        Require(Near(request.Feet[0], 8.5f), "Physics character: reversing across chunks lost stride.");

        request.Feet = Vector3f(0.0f, 0.0f, 6.0f);
        walkFor(hz, 2.0f, Vector3f(2.0f, 0.0f, 1.0f));
        Require(request.Feet[0] > 1.79f && request.Feet[0] < 1.81f && Near(request.Feet[2], 8.0f),
            "Physics character: oblique wall contact blocked tangential motion.");
        walkFor(hz, 1.0f, Vector3f(2.0f, 0.0f, 1.0f));
        Require(request.Feet[0] > 1.79f && request.Feet[0] < 1.81f &&
            request.Feet[2] > 8.29f && request.Feet[2] < 8.31f,
            "Physics character: a corner gave way or drifted along a blocked contact.");
        walkFor(hz, 0.5f, Vector3f(-1.0f, 0.0f, -1.0f));
        Require(request.Feet[0] < 1.32f && request.Feet[2] < 7.82f,
            "Physics character: reverse movement could not leave the corner immediately.");

        request.MaxStepHeight = 0.34f;
        request.Feet = Vector3f(-0.5f, 0.0f, 0.0f);
        walkFor(hz, 1.4f, Vector3f(0.9f, 0.0f, 0.0f));
        Require(request.Feet[0] > 0.7f && Near(request.Feet[1], 0.3f),
            "Physics character: a legal step stalled at some time intervals.");
        for (float z : {-3.0f, 3.0f})
        {
            request.Feet = Vector3f(-0.5f, 0.0f, z);
            walkFor(hz, 1.4f, Vector3f(0.9f, 0.0f, 0.0f));
            Require(request.Feet[0] < 0.0f && Near(request.Feet[1], 0.0f),
                "Physics character: climbed a high step or entered a low ceiling.");
        }
        request.MaxStepHeight = 0.0f;
    }

    request.Feet = Vector3f(1.83f, 0.0f, 8.33f);
    request.Displacement = {};
    const auto cornerRecovery = MoveGroundedCharacter(*scene, request, kRecoveryDistance);
    Require(cornerRecovery.StartedOverlapping && cornerRecovery.RecoveredOverlap && cornerRecovery.Grounded &&
        cornerRecovery.Feet[0] < 1.81f && cornerRecovery.Feet[2] < 8.31f,
        "Physics character: could not recover from two shallow wall overlaps.");
    const auto disabled = MoveGroundedCharacter(*scene, request, 0.0f);
    Require(disabled.UnresolvedOverlap && disabled.WasBlocked && !disabled.RecoveredOverlap &&
        disabled.Feet == request.Feet, "Physics character: zero recovery budget changed the starting pose.");
    request.Feet = Vector3f(2.0f, 0.0f, 7.0f);
    const auto deep = MoveGroundedCharacter(*scene, request, kRecoveryDistance);
    Require(deep.UnresolvedOverlap && deep.WasBlocked && !deep.Grounded && deep.Feet == request.Feet,
        "Physics character: a deep overlap moved the capsule beyond the recovery budget.");
    request.Feet = Vector3f(0.0f, 3.0f, 0.0f);
    const auto airborne = MoveGroundedCharacter(*scene, request, kRecoveryDistance);
    Require(!airborne.Grounded && airborne.GroundNormal == Vector3f() && airborne.Feet == request.Feet,
        "Physics character: the query reported support in midair.");

    AddBox(*scene, Vector3f(-5.0f, 1.28f, 0.0f), Vector3f(1.0f, 0.1f, 1.0f), kUpperLayer);
    RefreshPhysicsColliders(*scene);
    request.Feet = Vector3f(-5.0f, -0.03f, 0.0f);
    const auto obstructed = MoveGroundedCharacter(*scene, request, kRecoveryDistance);
    Require(obstructed.UnresolvedOverlap && obstructed.Feet == request.Feet,
        "Physics character: floor recovery moved the capsule through a separate ceiling.");

    scene->EndPlay();
}
