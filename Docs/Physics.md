# Desktop physics

`libe.Physics` provides CPU rigid-body simulation through PhysX. The engine's desktop
`EditorEngine` target selects the module. Add `libe.Physics` to `additionalModules` in
external game editor and player targets that use physics, or select it through a game
module dependency. The player target must include it to load and package scenes
containing these component types. The source engine build needs no separately
installed PhysX SDK.

## Drop a box in Play In Editor

1. Add a Box for the floor. Give it position `(0, -0.5, 0)` and scale `(8, 1, 8)`.
   In Properties, add **BoxColliderComponent**. Its default size is `(1, 1, 1)`
   in the Actor's local space, so the top of the scaled collider is at Y = 0.
2. Add a second Box. Give it position `(0, 3, 0)` and unit scale. Add
   **BoxColliderComponent** and **RigidBodyComponent**, and leave the default mass of 1.
3. Press Play. The second box falls and rests with its center near Y = 0.5.
   Press Stop to return to the edit scene, where the second box remains at Y = 3.

The matching names in C++ are `BoxColliderComponent` and `RigidBodyComponent`.
Collider size is the full local side lengths. Mesh and collider are independent.
The BoxCollider and RigidBody returned by the Actor's component lookup define its
shape and mass. An Actor with a collider and no rigid body is
static. A rigid body needs a collider and must be on a root Actor. Static boxes
can be on child Actors when their world transform preserves their box axes.
Nonpositive or nonfinite box size or mass, degenerate scales and sheared static
boxes are skipped by the simulation.

## Simulation

The running Scene owns a separate PhysX scene for PIE and standalone play.
After Actor and Component ticks, the simulation runs fixed 1/60-second steps
with +Y up, gravity of −9.81, and up to eight catch-up steps. PhysX computes
dynamic poses and writes position and rotation back to Actors. Editing a
dynamic pose during play teleports that body without replacing its velocity.
Removing or deactivating its Actor or collider removes the body at the next
physics update. Changing collider dimensions or mass recreates the body.
Physics does not serialize velocities or write simulation state into the
editor scene. Existing `MovementComponent::MoveWorld` continues to apply
direct world displacement.

Run the existing `OffscreenEditorTests.EditorWorkspaceHandlesInputAndRendersViews`
test with `LIBE_TEST_PIE_PHYSICS=1` to exercise the native SDK, the reflected
components, and the actual Play and Stop controls without a desktop window.

## Downward ground queries

Include `PhysicsQueries.h` and call `FindGround` on the scene owner thread. The
start position is in world coordinates. The ray follows −Y up to the requested
distance and returns the closest hit, its surface normal, the distance from
the start and a weak Actor reference. A solid box containing the start point
does not hide a lower surface. The caller decides which slope is walkable.

```cpp
constexpr uint32_t kGroundLayer = 1u << 2;
deck.GetComponent<libe::BoxColliderComponent>()->SetCollisionLayers(kGroundLayer);
const auto hit = libe::FindGround(scene, libe::GroundQuery
{
    .Origin = ankleWorld,
    .MaxDistance = 0.25f,
    .CollisionLayers = kGroundLayer,
    .IgnoredActor = &character,
});
```

A collider belongs to the bit mask set on it, and the query includes it when
the masks share a bit. Boxes and height fields default to bit 0. Queries
include all layers by default. A zero collider mask excludes it from
queries and has no effect on rigid-body contacts.

The Play scene owns the query world. It is available from actor `BeginPlay`
callbacks until scene shutdown, which removes the backend before calling
actor `EndPlay`. The first query synchronizes box colliders, and a fixed-step
simulation update publishes later box edits. Call `RefreshPhysicsColliders`
if a query in the same tick must observe an added, removed, moved or resized
box or a changed layer mask. No query can hit an inactive or destroyed Actor.
The edit scene has no query world.

## Editable terrain collision

`SetHeightFieldCollision(actor, field, layers)` installs a static collider
from an existing CPU [HeightField](HeightField.md) while playing. Terrain
uses the actor's world transform, including scale when the transform has
orthogonal axes. The same actor can have a box collider. The running scene
retains the cooked collision data independently of the CPU field and
releases it on Stop or actor removal. `ClearHeightFieldCollision(actor)`
removes it immediately.

After `Refine` and `ApplyHeights`, pass the union of their changed chunk IDs to
`UpdateHeightFieldCollision(actor, field, dirtyChunks)`. This replaces only
those cooked triangle mesh shapes. It publishes a successful batch before
returning and retains the previous collision data if any chunk fails.
Duplicate chunk IDs are accepted. Call the full installation function again
after rebuilding the CPU field. Runtime terrain registrations are scoped to
the Play scene and do not serialize into authored scene assets.

## Kinematic capsule movement

Call `MoveCapsule` from the game tick on the Play scene that contains the
colliders. Pass world-space starting feet and displacement, the capsule
radius and its full height including both rounded ends. The game owns the
pose and applies the result. This query does not add a rigid body or apply
impulses to other bodies.

```cpp
auto transform = character.GetTransform();
const auto move = libe::MoveCapsule(scene, libe::CapsuleMove
{
    .Feet = transform.Position,
    .Displacement = desiredDisplacement,
    .Radius = 0.18f,
    .Height = 1.25f,
    .MaxStepHeight = 0.34f,
    .GroundSnapDistance = 0.34f,
    .CollisionLayers = kGroundLayer | kObstacleLayer,
    .IgnoredActor = &character,
});
transform.Position = move.Feet;
character.SetTransform(transform);
```

Capsule dimensions and distances use scene units. The walkable angle is in
radians, measured from +Y, and defaults to 45 degrees. Continuous PhysX
sweeps stop at blocking contacts and project the remaining displacement along
their faces. A horizontal move from floor contact can lift by up to
`MaxStepHeight`, continue horizontally if the capsule fits, and land on a
walkable surface. With `GroundSnapDistance` set, a level or descending move
can also follow a lower floor within that range. Set either distance to zero
to disable that behavior. The game supplies gravity, jumps and any additional
movement rules.

The capsule sweeps with a small separation tolerance. If a move starts
inside a collider, it returns the starting pose with `StartedOverlapping`
set. The caller resolves teleports or spawn overlap. Outside Play it returns
the starting pose with `WasBlocked` set. Use the same layer mask and
`FindGround` for short ankle probes when driving foot IK.

Use `MoveGroundedCharacter` with the same `CapsuleMove` to query ground
contact and opt in to initial-overlap recovery.

```cpp
const auto result = libe::MoveGroundedCharacter(scene, request, 0.06f);
if (result.Grounded && !result.UnresolvedOverlap && CanEnter(result.Feet))
{
    character.GetTransform().Position = result.Feet;
}
```

`Grounded` and `GroundNormal` describe walkable support at the final feet
position, including with zero displacement or zero snap distance. The normal
is zero without support. `AppliedDisplacement` is the difference between
the returned and starting feet, including steps, ground snap and recovery.
`WasBlocked` can be true with partial or tangential progress. Use the applied
displacement to drive animation. The game chooses whether to apply airborne
poses and retains its own movement restrictions and gravity.

Choose the recovery budget in world units. A value of zero disables recovery.
A successful adjustment sets both `StartedOverlapping` and `RecoveredOverlap`
and uses the recovered position to resolve the requested displacement. If
the adjustments exceed the budget or a separate collider obstructs recovery,
`UnresolvedOverlap` is set and the original pose is returned. Call with zero
displacement to recover after terrain or colliders move under an idle character.
Use a small budget appropriate for the capsule and the level geometry. Recovery
uses the local collision snapshot and has no history of the last safe pose.
