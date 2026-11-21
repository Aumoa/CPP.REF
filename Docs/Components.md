# Components and CameraComponent

Component derives from Object. Actor strongly owns its MakeShared-created components through SharedPtr;
Component and its engine-managed subclasses have generated reflection type metadata and support opt-in ticking. It has no Transform, scene ownership, serialization, activation or attach/detach callback API. Actor keeps the spatial Transform.
Component constructors run detached; Actor attaches ownership metadata only after
successful construction. Component's constructor is protected and its destructor
is public, virtual and noexcept. Detached concrete components remain usable as
native objects, but Actor-dependent behavior requires live attachment.

## Add, query and remove

```cpp
const auto actorHandle = scene->CreateActor();
auto actor = scene->GetActorReference(actorHandle);
const auto cameraHandle = actor->AddComponent<libe::CameraComponent>(libe::Camera
{
    .VerticalFovRadians = std::numbers::pi_v<float> / 3.0f,
});
if (auto* camera = actor->FindComponent<libe::CameraComponent>(cameraHandle))
{
    camera->GetCamera().NearPlane = 0.2f;
}

actor->RemoveComponent(cameraHandle);
```

Include Scene.h and CameraComponent.h and supply a live SharedPtr<Scene> named scene.
AddComponent<T>(arguments...) forwards arguments to a concrete public Component
derivative and returns a ComponentHandle. FindComponent(handle) returns Component*
(or const Component*). FindComponent<T>(handle) additionally checks native type.
GetComponent<T>() returns the first live match in slot order, including subclasses;
that order is not a gameplay contract. Multiple components of the same type are
allowed. Use explicit handles when a particular instance matters.

Typed lookup uses C++ dynamic_cast, including pointer adjustment for multiple
inheritance. It requires native RTTI; this is not HeaderTool reflection. Typed
search scans allocated slots and allocates nothing. Handle lookup is constant
time plus an owner-liveness check. There is no type registry or duplicated source
of truth for generated metadata.

ComponentHandle is a 16-byte identity: owner registry ID, slot index, generation.
The registry is allocated lazily on first attachment, preserving Actor's noexcept
default constructor and avoiding a registry allocation for actors without
components. Registry IDs are never reused; ClearComponents preserves generations,
and exhausted slots retire instead of wrapping. Handles reject other Actors,
removed components and Actor address reuse. IsNull means unassigned, not alive;
resolve through a live Actor or call IsComponentAlive. Handles hold no owning
reference and contain no Actor/Scene pointer. Resolve ActorHandle first when the
Actor itself may have been deleted.

GetComponentReference(handle) returns another SharedPtr<Component>, or
SharedPtr<const Component> from const Actor. Missing/stale/wrong-owner handles
return empty. Keep WeakPtr for non-owning relationships. RemoveComponent,
ClearComponents, direct Object.Destroy, Actor removal and parent destruction
invalidate all retained child references immediately. External strong references
cannot prevent removal; existing call borrows can postpone physical destruction.
An active child call may therefore outlive its parent physically, with its owner
and handle already cleared before the registry releases its lifetime pin.

GetOwner()/GetHandle() expose non-owning attachment metadata. Metadata is cleared before the
derived Component destructor runs. Component addresses remain stable while alive,
including across slot-vector growth. Lookup pointers/references are borrowed: do
not delete them or retain them across operations that can remove them. Actor
accepts newly constructed components only, not adoption of external allocations.

## Iteration and lifetime

ForEachComponent snapshots entry handles. Its const overload supplies const
Component&, while the mutable overload supplies Component&. Removal invalidates
lookup immediately, skips later visits and defers physical destruction until the
outermost component operation on that Actor exits. Additions are excluded from
that existing snapshot. Nested visits make their own snapshots. ClearComponents
removes the then-live population; additions after it returns survive. Exceptions
unwind guards and flush removal at the outermost boundary; prior successful
mutations are not rolled back.

Operation scopes also pin MakeShared-owned Actors and Scenes during callbacks,
construction and cleanup. Stack/unique-owned parents still require the caller
to keep them alive. The guarantees cover references held by component callbacks, not arbitrary raw
pointers retained by callers. An enclosing Scene iteration protects Actor lifetime;
it does not, by itself, retain every Component previously queried from that Actor.

Component operations temporarily borrow a Scene-owned Actor through Scene's
existing destruction boundary. If a constructor/callback/removal destructor
requests Actor deletion, Scene invalidates the Actor and all component lookups
immediately, but retains memory until the active component operations and any
outer Scene iteration finish. Failed construction cannot publish a component
into a logically deleted Actor. A handle returned after user cleanup side effects
is still identity only; resolve it before use. User code must keep stack/unique-owned Actors
and Scenes alive for the duration of operations on them.

During component-storage cleanup, reentrant AddComponent/ForEachComponent reject
with std::logic_error, RemoveComponent returns false and ClearComponents is a
no-op. A Component destructor can request Actor deletion through a separately
held live Scene reference outside Scene cleanup; the component-operation borrow
makes that deletion safe. During Scene cleanup, Scene's existing rejection rules
still apply. Native destructors are not gameplay lifecycle hooks.

Scene prepares an Actor for destruction before invoking its derived destructor:
all owned components are first invalidated and detached, and attachment is closed.
Components with an independently active call borrow may finish after the derived
Actor destructor; otherwise their destruction precedes it. MakeShared-owned
detached Actors also invalidate children through their destruction notification.
For legacy stack/unique-owned detached Actors, normal C++ ordering runs the derived
Actor destructor before the Actor base destructor performs component cleanup. Do not depend on derived
Actor state or virtual dispatch from component destructors. Component ownership
also works without a Scene. No parent-child transform or cross-owner transfer is
implemented.

All Actor component and Scene access is serialized on the owner thread. Internal
Scene borrowing is a lifetime fence, not a mutex or cross-thread reference model.
Storage uses one lazy registry allocation, one object allocation and one control-block allocation per Component, and a
slot vector with one physical-lifetime pin per occupied slot. Snapshot visits temporarily allocate 16 bytes per live Component;
clear/typed search scan slot capacity. Intrusive free/pending lists make cleanup
allocation-free. No std::shared_ptr/std::weak_ptr or std::function allocation is used.

## CameraComponent

CameraComponent owns the existing Camera optics value and exposes GetCamera()
(mutable/const) plus CreateRenderView(viewport). It derives the pose from its
live owner's Transform. It adds no duplicate position, rotation or local offset;
Camera's existing scale-ignore and projection validation rules remain unchanged.
Detached or logically removed cameras reject view creation with std::logic_error.
RenderView still owns values and survives Component/Actor removal.

The editor bootstrap explicitly selects an ActorHandle + ComponentHandle. Its
camera Actor has pose (0.2,0.1,1) and a perspective CameraComponent with 90-degree
vertical FOV. The triangle Actor and output remain unchanged. There is no global
active camera and no automatic camera priority or discovery policy. Independent
editor camera tools can still use plain Camera/RenderView outside a Scene.
CameraActor convenience classes, Component activation/update scheduling,
serialization/bindings and general mesh/scene rendering remain separate work.
See [Camera.md](Camera.md) and [Scene.md](Scene.md).

## Validation

ComponentTests.cpp covers typed/base/multiple-inheritance queries, const access,
wrong/stale handles, Actor address reuse, deferred self/next removal, growth,
nested visits and exceptions, clear/add semantics, failed construction, cleanup
reentry, Actor deletion from component callbacks/constructors/destructors,
component-before-Actor teardown and CameraComponent view snapshots. C# xUnit builds
and runs the probe through BuildTool in Debug/Release:

```powershell
dotnet test Source/Tools/BuildTool.Tests/BuildTool.Tests.csproj --filter FullyQualifiedName~ComponentTests
```

Standalone probes link Object.cpp, Actor.cpp, Scene.cpp, Component.cpp,
CameraComponent.cpp, Camera.cpp and RenderView.cpp with Core/Numerics/Engine/Rhi
include roots. No GPU/window initialization is needed for those probes. Generated
binaries, captures and sanitizer outputs stay under ignored Artifacts/Tests.

Validated on 2026-11-15: all 55 C# tests passed; the expanded Component probe also
passed MSVC Debug/Release, Clang 20 with `-O2 -Wall -Wextra -Wpedantic -Werror`,
and GCC AddressSanitizer + UndefinedBehaviorSanitizer. Windows D3D12 and WSLg
Vulkan Debug window probes passed with the explicitly selected CameraComponent,
including resize/restore, idle wait and normal teardown. WSL is software Vulkan;
no rendering-performance claim follows from these lifetime checks.

Shared ownership regression probes also retain const/mutable/weak Component views,
force direct destruction during iteration, release a detached shared Actor during
its callback, release a shared Scene during component callbacks, and keep a child
borrow beyond both parents' physical destruction. Existing registry identity,
snapshot, constructor failure and cleanup-reentry checks remain applicable.
