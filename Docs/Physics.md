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
