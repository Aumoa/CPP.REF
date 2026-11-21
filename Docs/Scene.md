# Scene ownership and Actor handles

Scene derives from Object and strongly owns MakeShared-created Actors through SharedPtr. It is noncopyable
and nonmovable. It has generated type metadata and supports ticking, but has no serialization,
Actor hierarchy, reflection factory or GC integration. Actors now own
[Components](Components.md); Scene retains ownership of the Actors. Detached Actors
remain constructible for existing native code/tests. The editor's diagnostic
triangle now gets its model transform from a Scene-owned Actor; this is not a
general scene renderer or mesh registration system.

## Create, resolve and destroy

```cpp
const auto scene = libe::MakeShared<libe::Scene>();
const auto handle = scene->CreateActor<libe::Actor>();
if (auto* actor = scene->FindActor(handle))
{
    actor->SetTransform(libe::Transformf
    {
        .Position = libe::Vector3f(1.0f, 2.0f, 3.0f),
        .Rotation = libe::Quaternionf::Identity(),
        .Scale = libe::Vector3f(1.0f),
    });
}

scene->DestroyActor(handle);
// scene->IsAlive(handle) is now false; scene->FindActor(handle) returns nullptr.
```

CreateActor<T>(arguments...) supports concrete publicly derived Actor types and
forwards constructor arguments. It returns an untyped identity; FindActor returns
Actor* (const Actor* for a const Scene). No reflection/type registry is implied.
The Actor is registered only after its constructor completes, then receives its
GetScene()/GetHandle() metadata. Failed construction does not publish an actor.
User constructor side effects are not rolled back. Detached actors report nullptr
and a null handle. The API does not adopt externally allocated or stack actors.

Scene keeps one strong reference per registered Actor. GetActorReference(handle)
returns an additional SharedPtr<Actor>, or SharedPtr<const Actor> for const Scene;
invalid/wrong-scene/stale handles return empty. WeakPtr can be constructed from
these references. DestroyActor, Clear, direct Object.Destroy and Scene destruction
invalidate all retained child references regardless of their strong count.
A SharedPtr arrow or Borrow can finish an already-started call after invalidation;
physical destruction then waits for that borrow too. Lookup pointers, callback references and
Actor.GetScene() are borrowed: never delete them or retain an Actor pointer across
an operation that can destroy it. Keep ActorHandle for longer-lived references
and resolve again through a live Scene. Actor addresses remain stable while alive,
including when the registry's slot vector grows.

## Identity and invalidation

ActorHandle is a 16-byte, copyable value containing a runtime Scene ID, slot index
and generation. It has equality and IsNull(); non-null does **not** imply alive.
Use Scene.IsAlive/FindActor for liveness. Handles neither keep actors/scenes alive
nor dereference a stored Scene pointer. After a Scene is destroyed, the handle is
still safe to store/compare, but there is no lookup without a live Scene.

Scene IDs are allocated monotonically within this engine instance and never
reused; exhaustion throws. They are not asset IDs, serialized GUIDs or network
identities. A new Scene, even at the same address, rejects old handles. Reusing a
slot increments its generation; exhausted generation counters retire that slot
rather than wrapping. Wrong-scene, null, deleted and stale handles resolve to
nullptr. DestroyActor returns false for those handles, making repeated deletion
harmless. Clear preserves identity history; it does not reset the Scene ID or
reinitialize slot generations.

## Iteration and mutation

All Scene operations, including const lookups/iteration, require serialized access
on one owning thread. Atomic Scene-ID allocation does not make registries thread
safe. MakeShared-owned Scenes are physically pinned through registry operations, including
creation, iteration, Tick and cleanup, so forced destruction or last release from
a callback safely unwinds that operation. Stack/unique-owned Scenes must still
outlive their callbacks. Engine keeps its root Scene in a SharedPtr and GetScene returns retained const/mutable
views. Shutdown, failed initialization and Engine destruction explicitly destroy
that Scene and invalidate children despite external references. GetScene returns
empty after shutdown; initialization recreates a missing/invalid root.

ForEachActor takes a callable receiving Actor&; the const overload supplies
const Actor&. Both snapshot entry handles and resolve each immediately before
calling the visitor. Iteration order is not a gameplay contract.

| Operation | Logical effect | Physical lifetime |
| --- | --- | --- |
| CreateActor | Live as soon as creation returns | Owned until destruction |
| DestroyActor outside iteration | Handle invalid immediately | Destructor runs before return |
| DestroyActor during iteration | Handle invalid immediately; later visits skip it | Retained until outermost iteration exits |
| Clear | Invalidates all currently live actors | Immediate outside iteration; deferred inside |
| Create during iteration | Newly created actor is live and resolvable | Excluded from that already-started snapshot |

The physical-lifetime entries above assume no independent active SharedPtr call
or Borrow; such a call may finish before the destructor runs even after registry
cleanup has detached the object. Strong reference counts alone cannot delay it.

Nested iterations make their own snapshots and can see actors created before
they start. They cannot flush an outer callback's borrowed Actor. Pending actors
remain attached for the current callback; GetScene/GetHandle are cleared when
registry cleanup releases its slot pin, before the derived destructor executes.
An independently borrowed invalid Actor can therefore finish with null attachment
metadata after its Scene is physically gone. GetActorCount counts only logically live
actors, excluding pending destruction.

Actors created **after** Clear returns inside a visitor survive that Clear.
Visitor exceptions propagate, unwind iteration guards and flush pending deletion
at the outermost boundary. Actor component operations also borrow through this
boundary so deleting an Actor from its Component callback cannot free it early.
Successful creations/deletions remain in effect; this
is not a transaction. The same rules apply when const iteration observes a Scene
that is mutated through a separate mutable owner reference.

Native destructors are cleanup only. During Scene registry cleanup, CreateActor and
ForEachActor throw std::logic_error, DestroyActor returns false and reentrant
Clear is a no-op. Do not initiate gameplay/registry changes from destructors.
These guards prevent reentry into partially cleaned storage; future lifecycle
callbacks require a separate contract. Actor destructors remain noexcept.

## Costs and engine lifetime

Scene uses one private-state allocation, a growable slot vector, and an object
allocation plus a reference-control-block allocation per Actor. Each occupied slot
also keeps one physical-lifetime borrow until cleanup. Identity handles do not use
reference counts; owning SharedPtr views do. Lookup and adding a pending Actor
slot are O(1), creation is amortized O(1) plus allocation/construction. Invalidating
an Actor also scans its Component slots to invalidate children, with physical
cleanup at the documented boundaries. Snapshot iteration scans slot capacity and
temporarily stores 16 bytes per live Actor; Clear scans Actor capacity and removes
their children. Nested visits allocate separate snapshots. These are
explicit bootstrap costs, not a claim of free iteration. Intrusive free/pending
slot lists allow destruction/guard unwinding without allocating memory.

Engine destroys its Scene before graphics/window shutdown. Member order also keeps
Scene destruction ahead of GPU/window teardown if normal C++ destruction performs
cleanup. Component ownership and CameraComponent are implemented; gameplay camera
selection policy, hierarchy, tick scheduling and cross-scene transfer remain future work. Camera/RenderView stay
scene-independent; see [Camera.md](Camera.md).

## Validation

SceneTests.cpp covers strong child ownership, external retained/weak references,
direct Object.Destroy, shared Scene release during mutable/const callbacks and
exception unwinding, borrowed children surviving parent destruction and virtual destruction, detached
metadata, failed construction, default/stale/wrong-scene handles, slot reuse,
Scene address reuse, slot growth while visiting, nested mutable/const visits,
self/next deletion, Clear followed by creation, visitor exceptions, destruction
reentry and continued operation afterward. Its C# xUnit wrapper builds/runs Debug
and Release through BuildTool:

```powershell
dotnet test Source/Tools/BuildTool.Tests/BuildTool.Tests.csproj --filter FullyQualifiedName~SceneTests
```

Native probes link CoreObject/Object.cpp, Engine/Actor.cpp, Engine/Scene.cpp and
Engine/Component.cpp;
no window or GPU initialization is required. Runtime captures and sanitizer
binaries stay under ignored Artifacts/Tests/.

Validated on 2026-11-15: all 53 C# tests passed, including native Scene probes in
MSVC Debug/Release. Linux GCC/Clang native probes passed; the expanded ownership,
iteration and exception tests passed GCC AddressSanitizer + UndefinedBehaviorSanitizer.
Windows D3D12 and WSLg Vulkan Debug window probes passed with the same projected
triangle, resize/restore, idle wait and normal shutdown. WSL uses software Vulkan;
no graphics performance claim is made by these lifetime tests.
