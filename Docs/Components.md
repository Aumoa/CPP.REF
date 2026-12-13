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
Callers can retain a selected CameraComponent through WeakPtr. The editor adds one camera to a new game scene.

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


## Runtime types and C# generics

Native Actor also exposes `AddComponent(const Type&)` returning SharedRef<Component>,
and mutable/const `GetComponent(const Type&)` returning retained Component/const Component
views. The argument must describe Component or a reflected descendant; unrelated types
are rejected before creation or lookup. Runtime lookup follows Type's base chain, scans
existing slots without snapshot allocation and returns the first live matching entry.
The native templates keep constructor arguments and RTTI behavior for existing native code,
including legacy unreflected test subclasses.

Type metadata owns an optional parameterless Object factory emitted by HeaderTool. It is
noncopyable/nonmovable, so address identity is stable. Type.IsAssignableFrom includes the
type itself and its reflected base chain. Type.CreateInstance returns SharedRef<Object>;
abstract types, inaccessible/missing parameterless constructors and non-Object types fail
with a normal native exception. Actor uses its existing ComponentScope and InsertComponent
path, preserving deferred deletion and rejecting a constructor that invalidates its owner.

The Engine Script assembly includes an authored partial Actor wrapper:

```csharp
using var actor = new libe.Actor();
var camera = actor.AddComponent<libe.CameraComponent>();
var sameCamera = actor.GetComponent<libe.CameraComponent>();
var anyComponent = actor.GetComponent<libe.Component>();
```

AddComponent<T>() requires T : Component and returns T; GetComponent<T>() returns T? when
no match exists. No CLR new() constraint is imposed: native constructor availability is
checked by the native factory for exact mapped types. C# subclasses instead run their
public parameterless CLR constructor and then use AttachComponent; failed attachment
disposes the new script object. Native metadata remains that of the mapped base.
CLR subtype queries continue through native-base candidates with FindNextComponent and
check the actual wrapper's CLR assignability, preserving slot order without repeated scans.
Root Component and abstract or
parameterized-only types can be queried, but cannot be added without an accessible native
parameterless constructor. Duplicates remain supported. Dispose releases a wrapper, while
Actor ownership preserves an ordinary mapped component; queries can recreate its disposed proxy.
Explicit Dispose of a C# subclass also destroys its native peer and removes it from the owner. Destroy,
ClearComponents and Actor destruction invalidate all retained wrappers as before.
RemoveComponent is also available through generated bindings; null or live foreign
components return false, while disposed/destroyed arguments follow the normal Object
boundary rejection rules. Successful removal invalidates retained component wrappers.

Non-generic C# overloads take System.Type, for example actor.AddComponent(typeof(CameraComponent)).
Authored generics pass typeof(T) to exactly the same authored overloads. Their mapped-only
paths call the generated AddNativeComponent/GetNativeComponent bindings. CoreObject declares the
const Type& to System.Type mapping publicly in its Rules, using a pointer-sized wire value
and TypeBinding.ToBoundary. Generated module initializers register exact CLR/native names:
automatic wrappers register their identity and factory together; public manual Object
mappings also generate identity registration in the provider assembly. No attribute search,
public native descriptor or generic-specific static cache is required.

NativeObjectRuntime owns the System.Type-to-address Dictionary. On first use it resolves
the registered native name without constructing an Object, then caches the address for the
active owner-thread session. Stopping the session clears addresses but retains CLR/native
name registrations; the same System.Type reconnects on first use in a later session.
Unregistered CLR-only subclasses never fall back to a registered base. The mapping supports
read-only inputs on the currently supported 64-bit targets; its required reverse converter
rejects use, and native type results remain unsupported. Metadata has no Object lease or
GC ownership; native addresses must not escape the active session or loaded target.

Validation uses the shared NativeRuntimeTests build: its existing Component probe checks
native runtime/const lookup and its ManagedComponents process enters the real .NET host
and exercises the generated overloads plus the authored generics. It covers base/exact/missing
queries, duplicate additions, constructor failures, constructor-driven owner destruction,
wrapper disposal/recreation, direct destruction and Clear/parent invalidation. The existing
object-binding fixture checks repeated address resolution, public manual type registration,
conversion rejection without a session and reconnection of the same System.Type after a
session restart. No separate full-engine fixture is built for each scenario.
The object-binding fixture writes/evaluates its authored definitions directly; it does not
launch IDE generation as setup. Editing-project generation is validated separately.

The Windows focused BuildTool suite passed 40 cases, including the shared Debug/Release
runtime and object-binding fixtures; the corresponding four native/interop cases passed
on WSL Linux. HeaderTool's 52 cases passed on both hosts. Actual EditorEngine Debug builds
and editing-project generation passed on Windows and Linux, including all eight Script
assemblies. These checks exercise CPU behavior, hosting and builds; they do not claim new
window or GPU validation.
The focused Linux Component probe also passed AddressSanitizer and UndefinedBehaviorSanitizer
with leak detection, instrumenting Object, ObjectReferencer, Type, Actor, Scene and Component.

## Skeletal pose post-processing

`SkeletalMeshComponent::SetPosePostProcessor` registers one native C++ callback per mesh
instance. Each tick with a mesh and a clip samples the current pose, applies any clip
blend, and calls the processor on the scene's owning thread before building the skinning
palette. Set the playback rate to zero to hold the clip cursor while continuing to
evaluate the callback. Pass an empty callback to restore the sampled pose on the next
tick. Edits apply to the current mesh's evaluated pose only.

```cpp
auto rightFootTarget = std::make_shared<libe::TwoBoneIkTarget>(initialTarget);
mesh.SetPosePostProcessor([rightLeg, rightFootTarget](libe::SkeletalPose& pose)
{
    if (!pose.SolveTwoBoneIk(rightLeg, *rightFootTarget))
    {
        ReportInvalidLegChain(rightLeg);
    }
});

mesh.SetPlaybackRate(0.0f);
rightFootTarget->Position = newAnklePosition;
// When the correction is no longer needed:
mesh.SetPosePostProcessor({});
```

`GetNodes` exposes the rig's ordered nodes. Resolve `TwoBoneIkChain` indices against
the current rig and use indices for a directly connected root, middle and end.
`GetLocalTransform` and `GetModelTransform` return the current transforms by value.
`SetLocalTransform` updates the model transforms before the next read or solve, so a
processor can apply a pelvis adjustment followed by leg IK. Convert world positions
to skeleton model space before supplying the target and pole point. The solver
clamps unreachable targets, holds both segment lengths, and uses the current bend
when the pole is collinear and the input pose has a bend to use. Weight is clamped
to `[0, 1]` and blends rotations. The end keeps its input model rotation unless an
explicit model-space rotation is supplied. The solver returns false and preserves
the input pose for invalid chains, degenerate segments, or unsupported scale. Positive
uniform scales are supported through the middle joint's ancestors and at that joint.
The end joint also accepts positive nonuniform scale.

Use the borrowed `SkeletalPose` only during its callback. Read or update persistent
inputs on the scene owner thread. Animation controls and processor registration can
be changed between evaluations. Clear game-DLL callbacks before unloading their
code if their mesh components outlive the Play scene. For several mesh parts using
the same rig, assign the same processor and input snapshot to each part and keep
their clip, playback rate and blend start synchronized. Each component builds its own
skinning palette from the resulting pose and the mesh's inverse bind matrices.
