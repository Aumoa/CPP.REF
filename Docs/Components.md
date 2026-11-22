# Actor Components

Component derives from Object and carries reflection type metadata. Actor strongly owns
its Components through SharedPtr. Actor keeps Transform; Components have no independent
transform, hierarchy or activation model yet.

## Creation and typed queries

```cpp
#include "Scene.h"
#include "CameraComponent.h"
#include "WeakPtr.h"

auto scene = libe::MakeShared<libe::Scene>();
auto actor = scene->CreateActor();
auto camera = actor->AddComponent<libe::CameraComponent>();
libe::WeakPtr<libe::CameraComponent> selectedCamera = camera;
auto firstCamera = actor->GetComponent<libe::CameraComponent>();
actor->RemoveComponent(camera);
// camera and firstCamera are invalid; selectedCamera.Lock() is empty.
```

AddComponent<T>(arguments...) returns SharedRef<T>, preserving the actual requested type.
Construction runs detached; successful registration attaches borrowed GetOwner() metadata.
A throwing constructor, or one that destroys its owner, cannot publish a Component.
Actor creates new Components only; raw adoption and cross-owner transfer are not supported.

GetComponent<T>() returns the first matching SharedPtr<T>, or SharedPtr<const T> from const
Actor. Missing types return empty. Native RTTI supports subclasses and multiple/virtual
inheritance with correct pointer adjustment; this is not reflection lookup. Querying scans
allocated slots without allocating. Duplicates are allowed; keep the specific returned
reference when selecting an instance. libe::dynamic_pointer_cast<U>(pointer) provides a checked,
retained RTTI conversion over the same control block and returns empty on mismatch or
invalid input. It cannot remove constness or resurrect a destroyed object.

Retain a live borrowed Component through component.AsRef(); it preserves the borrowed
Component's const qualification and reuses the same control block. Use AsPtr when nullable
storage is needed and ContainsComponent for parent membership. There is no separate
GetComponentReference rewrapping API.

ContainsComponent tests live membership in this Actor. RemoveComponent accepts a shared
Component reference and rejects empty, invalid or foreign-owner values. ClearComponents,
removal, direct Object::Destroy and parent destruction invalidate every retained child
reference regardless of strong count. Reset releases only the caller's reference.
WeakPtr is the normal retained non-owning form; there is no ComponentHandle or separate
registry ID/generation. Reusing slots or Actor addresses cannot revive old references.

GetOwner() is borrowed attachment metadata, not an owning reference. IsAttached() checks
whether the Component and its owner are logically available; pending destruction may
leave a borrowed owner pointer until cleanup while IsAttached() is already false. Metadata
is cleared before physical deletion. Shared access must not be replaced with a raw pointer
held across reentrant deletion. Detached legacy stack Components remain supported in tests.

## Iteration and destruction

ForEachComponent snapshots the entry population as SharedPtr values, checks liveness
before each callback and supplies Component& (const Component& from const Actor).
Removing self or another Component invalidates it immediately; existing callback memory
is pinned until the outermost operation exits. Later visits skip removed values. Additions
are excluded from the current snapshot, including when they reuse slots. Nested visits
snapshot their own population; additions after ClearComponents returns survive that Clear.
Exceptions unwind guards and flush pending removal without undoing successful mutations.

Component operations pin MakeShared-owned Actors and their Scenes through callbacks,
construction and cleanup. Actor deletion invalidates its children immediately. Scene and
Actor teardown detach children before releasing slot borrows and running the derived Actor
destructor. A separately borrowed Component may finish after both parents are physically
gone, with null GetOwner(). Strong references alone do not delay forced destruction.
Legacy stack/unique-owned parents still require caller-managed lifetime; detached legacy
Actors follow ordinary C++ base-destructor cleanup order.

During component cleanup, AddComponent/ForEachComponent reject reentry, RemoveComponent
returns false and ClearComponents does nothing. Direct Object::Destroy notification still
drains pending slots. A Component destructor may request Actor deletion outside Scene
cleanup; operation scopes defer physical deletion safely. Native destructors are not
application lifecycle hooks. All registry operations require serialized owner-thread access.

Storage uses a lazy private registry, reusable slots and an object/control block per child.
Each occupied slot holds a physical-lifetime borrow, independent of strong counts. Private
indices support constant-time removal; there are no public slot identities. Snapshot vectors
retain strong references, while cleanup uses allocation-free pending/free lists. Typed queries
and Clear scan slot capacity.

## CameraComponent

CameraComponent owns Camera optics. GetCamera exposes mutable/const settings;
CreateRenderView(viewport) derives pose from the live owner's Transform, ignoring Scale.
There is no duplicate pose/local offset or global active camera. Detached/logically removed
cameras reject view creation. RenderView owns its values and survives camera destruction.
Engine explicitly selects CameraComponent through WeakPtr and independently uses the
triangle Actor's WeakPtr; rendering still composes existing SimpleRenderer and Slate passes.

## Validation

ComponentTests.cpp covers typed/base/multiple-inheritance/const queries, foreign and invalid
references, slot/owner-address reuse, deferred self/next removal, growth, nested exceptions,
clear/add semantics, construction failure, cleanup reentry, parent deletion during component
callbacks/constructors/destructors, independent child borrows and camera view snapshots.

```powershell
dotnet test Source/Tools/BuildTool.Tests/BuildTool.Tests.csproj --filter FullyQualifiedName~NativeRuntimeTests
```

The C# xUnit fixture builds/runs the native probe in Debug and Release. Camera window/pixel
validation is separate; see PlatformBootstrap.md. Generated binaries/captures stay in Artifacts.
