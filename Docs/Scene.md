# Scene ownership and Actor references

Scene derives from Object and strongly owns MakeShared-created Actors through SharedPtr.
It is noncopyable/nonmovable and supports type metadata and ticking. Actor membership
uses a flat registry with a separate parent graph. Scene file I/O uses a separate API.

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

The non-template CreateActor(const Type&) follows the same registration path and returns
SharedRef<Actor>. It requires Actor or a reflected descendant with an accessible concrete
parameterless native constructor. Reflection ancestry is checked before construction.
The Scene is borrowed through construction and registration, and AddActor checks cleanup
state again afterward; a constructor that destroys its Scene cannot publish an Actor.
Native templates retain their constructor arguments and support unreflected native subclasses.

DestroyActor accepts SharedPtr<Actor>, including implicitly converted derived references.
It returns false for empty, destroyed or other-Scene Actors. ContainsActor accepts a const
Actor shared view and tests membership, independently of whether another detached Actor
is alive. A SharedPtr converted from the result can be reset to release only that caller's ownership: the Scene still owns its Actor.
DestroyActor and direct Object::Destroy invalidate the Actor and its descendants
regardless of their strong count. Clear invalidates the entire registry. The Scene
walks subtrees using its registry links, then defers physical destruction through
the existing iteration guards. Repeated removal is harmless.

There is no ActorHandle, Scene ID or public slot/generation identity. Retained references
share the ObjectReferencer identity, so slot or parent-address reuse cannot revive an old
reference. WeakPtr stores a non-owning relationship; Lock returns empty after invalidation,
without needing a live Scene. SharedPtr equality compares control-block identity even
after destruction; use bool/IsValid for liveness. These identities are not serialization
or network IDs.

## C# creation and removal

```csharp
using var scene = new libe.Scene();
using var actor = scene.CreateActor<libe.Actor>();
using var camera = actor.AddComponent<libe.CameraComponent>();
using var runtimeActor = scene.CreateActor(typeof(libe.Actor));

actor.RemoveComponent(camera);
scene.DestroyActor(actor);
scene.Clear();
```

Authored CreateActor(System.Type) uses generated CreateNativeActor for exact registered
types, retaining the public TypeBinding mapping and session-local address Dictionary.
C# subclasses run a public parameterless CLR constructor and are then attached through
AddActor. Failed attachment disposes the new script object; already attached Actors are rejected.
Authored CreateActor<T>() passes typeof(T), without a
CLR new() constraint; CreateActor() creates Actor. Returned wrappers use the registered
most-derived factory and existing shared native leases, or preserve the newly constructed
CLR subclass identity. Unrelated types, abstract classes and missing parameterless constructors are rejected.

Scene.DestroyActor and Clear plus Actor.RemoveComponent are generated instance bindings.
For live receivers, null or live foreign children return false on removal. Other argument
rules follow the common Object boundary: disposed or destroyed wrappers are rejected,
rather than treated as null. Dispose releases an ordinary mapped wrapper's lease; for a
C# subclass it also destroys the native instance. Explicit removal,
Clear and parent destruction invalidate children regardless of external leases. New Actors
can be created after Clear while the Scene is alive.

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
Engine.GetScene returns a retained view of the live simulation scene when one is set,
or of the engine-owned scene otherwise. It returns empty after shutdown.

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
The shared ManagedComponents mode also exercises Scene generic/runtime/default creation,
native constructor failure and unsupported types, child removal and parent invalidation,
including a constructor that destroys its Scene. It reuses the common target build.

Windows and WSL Linux Debug/Release shared runtime suites passed with the native runtime-Type
creation probe and real C# Scene/component calls. Actual EditorEngine Debug builds and
editing-project regeneration passed on both hosts. The focused Linux Scene probe passed
AddressSanitizer and UndefinedBehaviorSanitizer with leak detection, instrumenting Object,
ObjectReferencer, Type, Actor, Scene and Component. These are CPU/hosting/build checks.

## Edit history

Properties Transform fields and Scene View gizmos update the editing Actor live.
Each completed field edit or gizmo drag records one before/after change. Escape
restores the active edit and leaves the history intact. The Edit menu and the
platform shortcut modifier with Z, Shift+Z, or Y replay committed changes.

Actor name and active state, and editable Component fields drawn by native and
C# Inspectors, use the same history. The editor compares the affected object's
state at the start and end of the gesture. It retains only changed fields,
including changes a setter makes to other serialized fields of the same object.
The native Object archive supplies nested field paths. C# uses mutable
`[Property]` members containing scalars, strings and structs composed of those
values. Replay merges changed leaves into the current values and repairs
collateral writes by setters. Setters must allow the requested combination of
values to be restored. A custom Drawer gets the same behavior when it edits
state captured by these contracts.

Actor and Component creation and deletion record type, owning object, order and
saved property values. Static Mesh and Material references are retained as shared
assets. Restoring an object creates a new instance and reconnects its editor ID
to earlier entries. Existing C++ and C# references to the deleted object remain
invalid. The editor keeps these IDs and snapshots in memory for the scene session.
Construction requires a reflected native factory or a supported C# constructor.

Scene entries share the workspace history with [Material edits](AssetEditing.md).
They survive selection changes and saves. Opening or creating another scene
discards entries for the previous scene. A new committed change after Undo
discards the redo branch. Scene asset serialization uses the same disk format.

Use `EditHistory::Execute` to apply an immediate editor action as one transaction.
Supply the reversible changes for a single scope. All of their targets must be
available before execution or replay. The history applies changes in order and
undoes them in reverse. If a step throws, that step is responsible for its own
cleanup. The history reverses the completed steps and preserves the cursor and
redo branch when rollback succeeds. A failed rollback clears the history and
reports the error. Live previews can use `Record` after committing a gesture.
SceneEdits owns scene editing IDs, scene object snapshots and Material assignments.

## Scene files

The Outliner shows the scene name above its Actors. A new scene appears as **Untitled** until
its first save. Use **Ctrl+S** (**⌘S** on macOS) or **File → Save Scene**. The first
save opens the platform file picker in the current project folder. Later saves write to
the active scene file. **File → Save Scene As** or **Ctrl+Shift+S** (**⌘⇧S** on macOS) opens the picker for
a new file. Choose a new path beneath the game's Assets directory. Linux loads the GTK 3 file picker on demand.
After saving, the Project panel opens the containing folder and selects the scene.

**File → Open Scene** lists Scene assets recursively below the project's `Assets`
folder by relative path. Double-click a Scene in Project to open it, or select
it and use **File → Open Selected Scene**. **File → New Scene** starts an untitled scene
with a Main Camera and a Directional Light. Stop Play In Editor before saving or changing scenes.
If there are unsaved changes, repeat the command for the same scene (including
another double-click) to confirm discarding them, or press Escape to cancel.

The editor reopens the last successfully opened or saved scene for the project on startup.
It records only the scene's GUID next to the dock layout under the ignored `Artifacts/Editor/`
directory. The scene can be moved or renamed with its metadata file. If it cannot be loaded,
the editor starts with an untitled scene. Unsaved edits are held in the current session.

Track both the `.libeasset` YAML payload and its `.libeasset.meta` file with `type: Scene`.
Overwriting a scene replaces its payload and preserves the metadata GUID. Save As creates
a new scene GUID. Version 1 stores base Actor names, active and tick flags, position,
quaternion rotation (X, Y, Z, W), scale and ordered components with tick flags. Camera,
Static Mesh, Directional Light and Movement have explicit codecs. Meshes use asset GUIDs
resolved from the engine and game asset roots. Selection, docking and Scene View navigation
remain editor state. Script subclasses and arbitrary reflected fields have no version 1 codec.

`SaveScene` serializes before replacing the destination. `LoadScene` fully restores a
detached Scene before returning. The editor installs it through `Engine::ReplaceScene`
on the owner thread, invalidating old scene and actor handles. An invalid file or unresolved
mesh GUID leaves the current scene and its edits intact. The version 1 reader rejects
unknown fields, unsupported types and YAML aliases, anchors and explicit tags.

## Scenes in Build

Choose **File → Build Settings** in a game project to open a separate window.
Select a platform and choose **Build**, then select an empty output folder.
The window starts on the current desktop platform. Changing platforms leaves
the project's scene list and player target unchanged.

| Platform | Player package | Build host |
| --- | --- | --- |
| Windows, Linux or macOS | Release executable and game content | Current desktop |
| [Android](NativeBuild.md#android-development-apk) | Development arm64 APK signed with a test key | Desktop with Android SDK, NDK and JDK |
| [iOS](NativeBuild.md#ios-development-app) | Unsigned Development arm64 device app | Apple silicon Mac with Xcode |
| iOS Simulator | Ad hoc signed Development arm64 simulator app | Apple silicon Mac with Xcode |

Mobile builds require a native windowed game player such as [SharedScene](NativeBuild.md#shared-native-game).
The editor stays on the desktop. Install the resulting package separately.
The iOS device app needs signing and provisioning before installation.
On Windows and Linux, selecting an iOS platform shows the Mac requirement and disables building.

**Build and Run** is available for the current desktop platform and starts the
executable reported by BuildTool after packaging succeeds. A modal in Build Settings shows the current
stage and blocks editing and gameplay input across the editor, including detached
panels. **Cancel** or **Escape** requests cancellation. Editing resumes after
BuildTool exits and cleans up any unfinished package. If the package was already
published, it is kept. The live build log is written to `Artifacts/Editor/PlayerBuild.log`.
Selecting the command again activates that window. Use **Add Open Scene** for
the current saved scene or **Add Selected Scene** for the scene selected in the
Project panel. Select a row to move it up or down, or remove it from the build
list. Removing a row leaves the scene asset on disk.

Changes save immediately to the game project's tracked `ProjectSettings/BuildSettings.yaml`.
If the new file is absent, the editor reads an existing `Build/Scenes.yaml` and saves
the list to the new location on the next edit.
The version 1 format contains an ordered list of scene asset GUIDs.

```yaml
version: 1
scenes:
  - 241f9ddf-8bbb-4ee9-a6aa-40fa0984a833
```

The list starts empty if the file is absent. Move or rename a scene together
with its `.meta` file to preserve the GUID. The editor retains unresolved
entries so they can be restored or removed.

BuildTool consumes this list for standalone game executables that depend on
Launch. It stages the selected scene files and their metadata, plus non-scene
game and engine assets, in `GameContent/Assets` beside the executable. Unresolved
scene GUIDs fail the build. A rebuild removes staged scenes that are no longer
listed. Non-scene assets are staged without pruning their dependencies.

Launch opens the first scene in the generated `GameContent/Scenes.txt` order
before the product's native Configure callback and the first frame. The game
uses an active scene camera at full window size. An empty scene list starts
with the engine's empty scene. Run the executable from any working directory
with its staged content and shaders beside it.

## Archive field payloads

New saves use YAML scene version 2. Actor and Component value state is generated
from LIBEPROPERTY fields, while the scene format keeps type construction,
attachment order and asset GUID resolution. Legacy version 1 scenes still load.
Packages contain typed positional LSC2 Scene and LMT4 Material payloads. Source assets stay YAML.
See [serialization](Serialization.md) for exact format boundaries and current
native/C# construction limitations.
