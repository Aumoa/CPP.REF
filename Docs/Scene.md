# Scene ownership and Actor references

Scene derives from Object and strongly owns MakeShared-created Actors through SharedPtr.
It is noncopyable/nonmovable and supports type metadata and ticking. Actor hierarchy,
serialization and general scene rendering remain separate work.

## Creation and removal

```cpp
#include "Scene.h"
#include "WeakPtr.h"

auto scene = libe::MakeShared<libe::Scene>();
auto actor = scene->CreateActor<libe::Actor>();
actor->GetTransform().Position = libe::Vector3f(1, 2, 3);
libe::WeakPtr<libe::Actor> selected = actor;

if (auto current = selected.Lock())
{
    current->SetTickEnabled(true);
}

scene->DestroyActor(actor);
// actor is invalid; selected.IsExpired() is true.
```

CreateActor<T>(arguments...) returns SharedRef<T>. It constructs the Actor completely
before registering it and attaching its borrowed GetScene() metadata. Failed construction
publishes nothing; constructor side effects are not transactional. Detached Actors remain
supported. There is no adoption of raw/stack/externally allocated Actors.

DestroyActor accepts SharedPtr<Actor>, including implicitly converted derived references.
It returns false for empty, destroyed or other-Scene Actors. ContainsActor accepts a const
Actor shared view and tests membership, independently of whether another detached Actor
is alive. A SharedPtr converted from the result can be reset to release only that caller's ownership: the Scene still owns its Actor.
DestroyActor, Clear, direct Object::Destroy and parent destruction invalidate retained
references regardless of their strong count. Repeated removal is harmless.

There is no ActorHandle, Scene ID or public slot/generation identity. Retained references
share the ObjectReferencer identity, so slot or parent-address reuse cannot revive an old
reference. WeakPtr stores a non-owning relationship; Lock returns empty after invalidation,
without needing a live Scene. SharedPtr equality compares control-block identity even
after destruction; use bool/IsValid for liveness. These identities are not serialization
or network IDs.

## Iteration and mutation

ForEachActor supplies Actor&, or const Actor& from a const Scene. It snapshots strong
references to the entry population and checks liveness immediately before each callback.
Retain a live borrowed visitor value with actor.AsRef(), or AsRef().AsPtr() for nullable
storage. The explicit-this API preserves const from the borrowed Actor. Check membership
separately with ContainsActor; no parent-specific rewrapping helper is needed.
Snapshots keep control blocks, not logically destroyed Actors, alive. An invalidated
Actor is skipped even when its slot has already been reused by a new instance.

- Removal hides the Actor immediately, but its slot's physical-lifetime borrow is
  released only after the outermost registry operation ends.
- Additions do not enter an existing snapshot. Nested visits make their own snapshots.
- Clear removes the currently live population; creations after Clear returns survive.
- Exceptions propagate and flush pending deletion when the outermost operation unwinds.
  Successful mutations are not rolled back.
- The const visitor cannot mutate its Actor, but another mutable owner may remove it.

GetActorCount counts logically live Actors only. Callback references and GetScene() are
borrowed. Attachment is cleared before the slot pin is released and before the derived
Actor destructor. An independent active ObjectBorrow can therefore finish after its
parent is physically gone, with null attachment metadata. New shared access to a destroyed
Actor throws. Strong counts alone cannot postpone explicit destruction.

Registry operations pin MakeShared-owned Scenes through callbacks, construction and cleanup.
Legacy stack/unique-owned parents must outlive their operations. All access requires the
owner thread; these pins are not synchronization. Engine owns its root Scene and explicitly
destroys it on shutdown, failed initialization and destruction despite external owners.
Engine.GetScene returns retained const/mutable views, and returns empty after shutdown.

During registry cleanup, creation/iteration throw std::logic_error, DestroyActor returns
false and Clear is a no-op. Native destructors are cleanup rather than gameplay callbacks.
Direct Object::Destroy still enters infrastructure notification and drains pending slots.

## Tick and storage

Tick snapshots Actors and their Components before invoking any user tick. Enabled Actors
tick before their enabled Components. Later additions wait until the next Tick, removals
skip later calls, recursive Tick is rejected, and delta seconds must be finite/nonnegative.

Storage uses one private-state allocation, a reusable slot vector and an object/control
block per Actor. Only private slot indices remain for constant-time removal bookkeeping;
no global ID allocation, generation counters or handle lookup API is needed. Occupied slots
retain physical-lifetime borrows. Snapshots allocate a vector and increment strong counts;
cleanup uses allocation-free intrusive pending/free lists. Clear scans allocated capacity.
The editor remembers the triangle and selected camera relationships through WeakPtr.

## Validation

SceneTests.cpp exercises typed creation, membership, empty/foreign/invalid references,
slot and parent-address reuse, nested/const visits, growth, exceptions, clear/add semantics,
constructor failure, direct destruction and cleanup reentry. It also covers retained
strong/weak views, parent final release during callbacks and child borrows surviving parents.

```powershell
dotnet test Source/Tools/BuildTool.Tests/BuildTool.Tests.csproj --filter FullyQualifiedName~NativeRuntimeTests
```

This C# xUnit fixture builds/runs the native probe in Debug and Release. GPU/window
validation is separate; see PlatformBootstrap.md.
