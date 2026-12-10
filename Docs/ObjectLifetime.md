# Object Reference Lifetime

## Available behavior

Object additionally retains optional shared immutable `ManagedTypeInfo` for an
authored C# subclass. Peer attachment assigns it once from the actual CLR type;
it has no public setter and ordinary native instances leave it empty. It stores
only owning strings, so peer detach/session shutdown does not invalidate its
identity. `GetManagedType()` is a borrowed view bounded by the Object lifetime.
It neither owns the managed wrapper nor changes reference-counting behavior.

Managed virtual proxy objects can attach one internal owner-thread lifetime observer to
their referencer. Count changes and logical invalidation notify it without allocation;
ordinary objects have no observer. The observer roots the managed receiver while native
owners exist beyond its wrapper lease, and releases that root on invalidation or when
only the wrapper lease remains. The observer is detached before proxy destruction and
at managed session shutdown. Explicit Dispose of an authored C# subclass also destroys
the native peer; finalizer releases continue through the owner-thread queue.

CoreObject provides owner-thread reference ownership for native objects created with `MakeShared<T>(arguments...)`. The factory constructs T completely, allocates a separate ObjectReferencer, attaches it to Object and returns one strong SharedRef<T> (include "SharedRef.h"). Failed constructors/allocation unwind normally. Object remains noncopyable/nonmovable; its protected noexcept constructor performs no allocation. Constructors cannot obtain a shared handle to themselves: attachment occurs after construction.

```cpp
#include "WeakPtr.h"

auto object = libe::MakeShared<MyObject>(arguments);
libe::SharedPtr<libe::Object> base = object;
libe::WeakPtr<MyObject> weak = object;
if (auto retained = weak.Lock())
{
    retained->Update();
}

libe::Object::Destroy(object);
// object.Get() is now nullptr; object->Update() throws std::runtime_error.
```

SharedPtr copies retain a strong reference; moves transfer it. Reset/destruction releases once. The last strong release immediately invalidates the object and destroys it when no call borrows remain. WeakPtr retains only the control block; Lock returns another strong handle only while the object is logically alive. Expired handles cannot resurrect it. Empty/invalid strong handles convert to false; Get returns nullptr. Destroy on empty/already-invalid handles returns false.

`Object::Destroy(shared)`, `shared.Destroy()` or a live object's `Destroy()` invalidate all views regardless of strong count. Invalid strong handles still retain their control block until reset/destruction; they can be copied or moved safely. GetStrongCount includes these handles and counts neither weak handles nor call borrows. The ObjectReferencer remains alive until the physical object, all strong/weak handles and all borrows are gone. GetReferencer returns a borrowed, read-only control-block pointer, valid only while the caller retains its lifetime. There is no global object registry.

`ObjectReferencer::HasFinishedDestruction()` lets an owner-thread caller with
a retained strong or weak handle observe when the derived destructor has
returned. The native game DLL loader uses this state before unmapping code
that can be reached by an active Actor borrow or its destructor.

Converting handles support public pointer-convertible base/const views, including multiple and virtual inheritance. The handles retain both the shared control block and an adjusted typed pointer. Conversion checks liveness before adjusting virtual bases, and no checked access relies on the cached pointer alone. libe::dynamic_pointer_cast<U>(pointer) performs a checked RTTI cast and returns empty for incompatible/invalid input. SharedPtr equality compares control-block identity, including invalid references; empty handles compare equal, while separately destroyed objects remain distinct. Null comparison and bool instead test liveness. Public raw-pointer adoption, independent ownership groups and public aliasing constructors are deliberately absent; cast helpers use private aliases over the existing group.

## Nonempty strong references

Include `"SharedRef.h"` for SharedRef, SharedPtr.AsRef and Object.AsRef definitions.
SharedRef independently stores ObjectReferencer* plus an adjusted T*, manages its own
retain/release operations and uses ObjectBorrow for calls. It contains no SharedPtr and
adds no control block, allocation or ownership group. MakeShared remains the sole factory and directly creates SharedRef<T> without an intermediate SharedPtr or checked promotion.

```cpp
#include "SharedRef.h"
#include "WeakPtr.h"

auto created = libe::MakeShared<MyObject>(arguments);
libe::SharedPtr<MyObject> pointer = created; // Nullable storage is explicit.
auto reference = pointer->AsRef(); // SharedRef<MyObject>, inferred by explicit this.
auto readOnly = std::as_const(*pointer).AsRef(); // SharedRef<const MyObject>.
auto nullable = reference.AsPtr();
libe::SharedPtr<libe::Object> base = reference; // Implicit Ref-to-Ptr upcast.
auto checked = static_cast<libe::SharedRef<MyObject>>(nullable); // Explicit, checked.
libe::WeakPtr<MyObject> weak = reference;
libe::SharedPtr<MyObject> retained(weak); // Explicit promotion; expired throws bad_weak_ptr.
```

Object.AsRef uses its existing referencer and acquires one strong reference. The explicit
this parameter preserves the caller's static derived type and const qualification; an
Object& still produces SharedRef<Object>. There is no Object.AsPtr: use AsRef().AsPtr().
Construction must have completed through MakeShared: stack/unique-owned Objects and
constructor-time calls throw std::logic_error. Logically destroyed but physically borrowed
objects cannot acquire a new self reference; they throw std::runtime_error.

SharedPtr.AsRef and explicit Ptr-to-Ref conversion reject empty/destroyed sources with
std::runtime_error, acquire exactly one strong reference on success and leave the source
unchanged. Public base/const conversions are implicit; downcasts and const removal are
not implicit. Bool conversion is explicit. No default/null/raw-pointer construction, null
assignment or Reset is available on SharedRef; use optional when an owner may be absent.
AsPtr and implicit Ref-to-Ptr conversion retain the same group even after invalidation,
without resurrecting the object. WeakPtr construction retains only the control block.
WeakPtr.Lock returns empty when expired; explicit SharedPtr construction instead throws
std::bad_weak_ptr, matching the standard weak-promotion distinction.

Copies and moves of SharedRef both retain one strong reference and leave the source bound;
moving is intentionally copy-like and noexcept. Assignment acquires incoming ownership
before releasing the old object; self-copy/self-move and Swap preserve nonempty ownership.
SharedPtr moves transfer ownership and empty the source instead.

Nonempty ownership does not guarantee perpetual liveness: explicit Destroy invalidates
Ref/Ptr/Weak views regardless of counts. IsValid/bool become false and Get returns nullptr.
New arrow/dereference/Borrow calls reject access, while active ObjectBorrow calls finish.
Invalid references remain copyable/convertible without reading freed virtual-base data.
SharedRef directly supplies the same full-expression borrow safety as SharedPtr, including
self-destruction, owner replacement during a call and exception unwinding. Owner-thread
requirements and Debug diagnostics apply equally. Object-valued bindings now transfer lease-backed SharedPtr/SharedRef values; see Bindings.md.

## Standard-style pointer casts

```cpp
#include "SharedRef.h"
#include <memory>

using std::static_pointer_cast;
using std::dynamic_pointer_cast;

auto base = static_pointer_cast<libe::Object>(pointer); // libe overload through ADL.
auto derived = dynamic_pointer_cast<MyObject>(base);   // Nullable SharedPtr<MyObject>.
auto baseRef = static_pointer_cast<libe::Object>(reference); // SharedRef<Object>.
auto checkedPtr = dynamic_pointer_cast<MyObject>(baseRef);  // Failure can be empty.
auto stdPointer = std::make_shared<int>(42);
auto stdConst = static_pointer_cast<const int>(stdPointer); // std overload.
```

The free functions live in libe, with standard spellings for ADL interoperability.
Qualified std::static_pointer_cast/std::dynamic_pointer_cast still accept std::shared_ptr
only. Adding custom overloads to namespace std is undefined behavior under the
[C++ namespace rules](https://eel.is/c++draft/namespace.std); the engine does not do so.
DynamicCast member functions have been removed.

Static casts retain the owning kind: Ptr-to-Ptr and Ref-to-Ref. Static downcasts have the
same type preconditions as native static_cast; they add no dynamic type checks. Dynamic
casts always return nullable SharedPtr, including from Ref. Casts cannot remove const.
Both kinds preserve adjusted pointers for multiple/virtual inheritance where the native
cast is legal, and never inspect freed RTTI or virtual bases for invalid sources.

Lvalue Ptr casts retain once. Rvalue Ptr static casts transfer the group and empty the
source; successful rvalue dynamic casts do likewise, while failed dynamic casts leave the
source unchanged. Ref casts preserve source ownership even for rvalues. Failed dynamic
casts acquire no ownership. These operations do not adopt raw pointers or create groups.

## Calls, invalidation and reentrancy

SharedPtr::operator-> returns a move-only ObjectBorrow proxy. C++ keeps that proxy until the full expression ends, so a method call remains physically valid if it destroys itself or resets the calling SharedPtr. Logical invalidation is immediate: other SharedPtr access fails and WeakPtr::Lock returns empty even while the active call is completing. Checked arrow, dereference and Borrow on an empty/destroyed handle throw std::runtime_error.

For several statements or a native/managed boundary call, retain an explicit borrow:

```cpp
auto call = object.Borrow();
call->Begin();
call->Finish();
```

Existing borrows may finish after invalidation. Physical destruction runs when the last borrow ends, including exception unwinding. Borrow moves transfer the pin; copies are forbidden. A moved-from borrow rejects access. Get returns an unpinned raw pointer and operator* returns an unpinned reference: never retain them across Destroy, owner release or reentrant work. For example, `(*object).Update()` does not provide the automatic call pin of `object->Update()`.

The control block marks invalidity before invoking any destructor and pins itself through complete derived/base/member cleanup. A weak self-reference released by member destruction cannot reclaim a still-executing control block. Strong reference cycles are not collected; prefer weak back-references.

## Registry invalidation

On the first forced Destroy or last strong release, ObjectReferencer marks the object invalid and invokes Object.OnDestroy exactly once before physical deletion. This protected virtual is reserved for infrastructure bookkeeping, not gameplay callbacks. The control block pins itself and the object through the notification, including recursive Destroy and registry reference release. Actor and Component seal their overrides so subclasses cannot skip registry detachment or child invalidation.

Scene strongly owns Actors; Actor strongly owns Components. CreateActor/AddComponent return typed SharedRef values and GetComponent returns retained const/mutable typed views. Engine selections and other retained non-owning relationships use WeakPtr; ActorHandle/ComponentHandle and their IDs/generations have been removed. Their removal APIs and direct Object.Destroy converge on the same pending-slot lists. Each occupied slot also retains one physical-lifetime borrow, released only after attachment metadata is cleared at the existing outer operation boundary. This pin is not a strong reference and cannot make a destroyed SharedPtr valid. External strong references retain only the control block after removal. A separately active child call may finish after its parent is physically gone; its attachment metadata has already been cleared.

Protected BorrowLifetime supplies an optional physical pin for registry operations on MakeShared-owned parents. Legacy stack/unique-owned parents have no referencer and require caller-managed lifetime. The optional pin does not establish another ownership group. Registry back-pointers remain borrowed attachment metadata rather than owning references; clearing them before releasing slot pins prevents cycles and dangling parent access. WeakPtr remains available for application relationships retained outside the registry.

Panel strongly owns shared Widget children, with a borrowed parent pointer. AddChild retains; RemoveChild explicitly detaches without destruction for reparenting. ClearChildren, parent destruction and direct Object.Destroy invalidate retained children, while existing borrows can finish after detachment. No perpetual slot borrow is needed because Panel has no callback iteration API; ClearChildren instead removes live entries and detaches all children before invoking destruction. Panel operations pin their shared owner through reentrant cleanup. Engine similarly retains and explicitly destroys its root Scene; Engine.GetScene returns shared const/mutable views. See SlateCore.md for the distinction between detachment and deletion.

## Thread and existing-owner boundaries

All handle operations, dereferences, destruction and final releases involving a nonempty control block must occur on its creation thread. Builds with DO_CHECK enabled diagnose violations with check, including in noexcept handle destructors. Builds with DO_CHECK disabled omit this diagnostic; thread affinity remains a required precondition and wrong-thread access has no safety guarantee. Counters are intentionally non-atomic. This catches incorrect use rather than implying synchronized access. Moving a handle does not transfer thread ownership. Empty handles have no owner thread. The owner thread must outlive its nonempty handles and borrows. SharedPtr itself still has no foreign-thread release operation; the ObjectBinding bridge queues separate preallocated leases and releases their SharedPtr values on the owner thread.

Legacy stack Objects and ordinary unique_ptr Objects have no referencer and member Destroy rejects them with std::logic_error. MakeShared returns SharedRef for new engine-owned Object-derived instances; SharedPtr is used for nullable ownership, including Widget trees and root Scenes; legacy forms remain focused compatibility tests. Scene and Actor registries instead create their children with MakeShared and retain them through SharedPtr; see Scene.md and Components.md. Do not wrap/adopt them or manually delete a MakeShared-owned object. Shared objects are exclusively destroyed through reference release/Destroy; raw external deletion cannot honor in-progress calls. Object's destructor invalidates a surviving block defensively, but this is not an external-deletion ownership API.

The ObjectBinding bridge now uses this foundation for generated parameterless C# constructors. SafeHandle leases retain SharedPtr values, support forced Destroy, enqueue finalizer/foreign-thread releases, and drain on the owner thread through Collect or session shutdown. It does not change SharedPtr thread affinity. Native results reuse live undisposed wrappers through a weak identity registry or create a registered most-derived proxy; managed virtual peers retain the CLR receiver while native owners remain, release that root on invalidation, and detach on destruction/shutdown. Desktop Launch now initializes the session around Script startup and the native engine loop, draining it before Engine shutdown. See Bindings.md for explicit initialization and error-token ownership.

## Validation

`dotnet test Source/Tools/BuildTool.Tests/BuildTool.Tests.csproj --filter FullyQualifiedName~NativeRuntimeTests` runs the shared CPU suite, including CoreObject/Tests/ObjectLifetimeTests.cpp, through one common Debug build. It exercises SharedRef construction and conversions, strong and weak ownership, forced destruction, stale access, failed construction, active borrows and exception unwinding. Debug `check` diagnoses owner-thread access and counter underflow at their source. One isolated child process verifies that a foreign-thread access fails with the expected diagnostic. Set `LIBE_TEST_RELEASE_RUNTIME=1` to also exercise the supported lifetime behavior in optimized code. Tests, binaries and fixtures stay beneath Artifacts.

The native lifetime probe also passes GCC 14 AddressSanitizer, UndefinedBehaviorSanitizer and leak detection on WSL Linux, with the control block, object implementation and test translation units instrumented. This complements the production MSVC/Clang Debug/Release builds.

Scene/Actor/Component migration validated on 2026-11-21: Windows MSVC and WSL Linux Clang passed all ten selected ObjectLifetime/Scene/Component/Tick/Movement checks across Debug and Release. Both actual EditorEngine Debug targets built successfully. GCC 14 ASan/UBSan with leak detection passed the expanded Scene and Component native probes, instrumenting Object, ObjectReferencer, Actor, Scene, Component and test translation units. Cases include direct raw Destroy releasing the sole registry reference, sibling/parent invalidation during cleanup and shared parent final release inside callbacks. These are CPU lifetime checks, not GUI or performance measurements.

Widget/Engine migration validation on 2026-11-21 additionally passed the 11 selected Widget/TextBlock/Scene/Actor/reflection checks on each Windows and WSL Linux, HeaderTool's 11 tests, and GCC 14 ASan/UBSan/leak checks instrumenting the Widget and Panel lifetime paths. Both Debug editors passed the actual visible-window output/resize/suspend/camera/close smoke probes. See SlateCore.md for the covered ownership cases.

Actor/Component reference API unification validated on 2026-11-22: Windows and WSL Linux passed the focused lifetime, Scene, Component, Tick, Movement, Actor/numerics, constructor-binding and hosting checks, including native Debug/Release probes. HeaderTool's 47 tests passed on both hosts. The final Scene/Component probes also cover retaining borrowed visitor values through the owning registry and rejecting invalid/foreign values. Both editing projects were regenerated, and both actual Debug editors passed output, resize, suspension, camera movement and normal-close probes. GCC 14 ASan/UBSan with leak detection passed ObjectLifetime, Scene and Component probes with Object, ObjectReferencer, Actor, Scene and Component implementations instrumented; other linked engine/dependency archives used their normal Debug builds. This validates CPU ownership paths, not complete renderer instrumentation or performance.

Independent SharedRef/self-reference/cast validation (2026-11-22): the shared NativeRuntimeTests suite passed Debug/Release on Windows MSVC and WSL Linux Clang, and both actual EditorEngine Debug targets built successfully. The lifetime probe covers derived/const explicit-this results, constructor/legacy/destroyed self-reference rejection, explicit nullable-to-nonempty and weak promotion, implicit Ref-to-Ptr views, Ref.AsPtr identity/counts, ADL coexistence with std pointers, virtual/multiple-base casts and rvalue transfer/failure semantics. GCC 14 ASan/UBSan with leak detection passed the ObjectLifetime, Scene and Component probes with their lifetime implementations instrumented and remaining normal Debug archives linked. No rendering behavior was changed; these checks do not claim a new GUI or performance result.

## Access cost and optimization

The normal IsAlive/AddBorrow/ReleaseBorrow paths are inline. Releasing a borrow on a live object only decrements its count; the last borrow of an invalidated object enters an out-of-line FinishBorrow path for destruction/control-block reclamation. Destroyed-access exception creation also stays out of line. Empty/destroyed-access checks and call lifetime pins remain active in Release. Reference/borrow counters use ordinary increments: reaching size_t overflow would require more simultaneous retained handles or active borrows than addressable memory can represent, so these internal counters do not check overflow on every increment. SharedPtr arrow constructs its proxy directly; a dying proxy releases its pin without routing through move-assignment's Reset bookkeeping. Debug retains ordinary callable helpers for debugging, rather than forcing inlining globally.

A Windows x64 MSVC 14.52 diagnostic probe used the production /Od /MDd and /O2 /MD options, without LTO: a tiny non-inlined method in a separate translation unit, 2,000,000 dependent calls per sample, seven rotated-order samples, median time and matching checksums. No allocation occurs in the timed normal path. The measurements cover hot data, not scattered objects or complete frame workloads. The one-off source, assembly listings and raw samples are ignored beneath Artifacts/Benchmarks/ObjectArrow/.

| Path | Debug before | Debug after | Release before | Release after |
| --- | ---: | ---: | ---: | ---: |
| Raw pointer, validated before loop | 0.88 ns | 0.88 ns | 0.88 ns | 0.88 ns |
| Checked Get on every call (no call pin) | 8.37 ns | 7.25 ns | 1.06 ns | 0.88 ns |
| SharedPtr arrow with a call pin | 25.08 ns | 22.22 ns | 2.74 ns | 1.36 ns |
| One Borrow around the loop, borrow arrow per call | 6.59 ns | 6.36 ns | 1.06 ns | 0.88 ns |

The raw/Get/batched-borrow cases have different lifetime contracts. A batch borrow permits an already-started operation to finish after logical invalidation, while a fresh shared arrow checks liveness for every new call. Do not replace one with another without reviewing callback/invalidation behavior.

Illustrative game-code estimates, using the measured post-change arrow-minus-raw difference (about 21.34 ns Debug and 0.48 ns Release):

| Assumed accesses in one frame | Debug added time | Release added time |
| --- | ---: | ---: |
| 1,000 Actors x 10 accesses = 10,000 | 0.21 ms | 0.005 ms |
| 10,000 Actors x 20 accesses = 200,000 | 4.27 ms | 0.096 ms |
| Dense getter loop with 1,000,000 accesses | 21.34 ms | 0.48 ms |

These are arithmetic projections, not measured engine frequencies or FPS. Scene/Actor child registries, Widget trees and Engine-owned root Scene now use SharedPtr. Calls such as actor->Tick(deltaTime), movement updates reading owner state, AI target queries or widget property access illustrate possible consumers. A method doing 100 ns of useful work would add roughly 0.5% for the measured Release proxy overhead; a 1 us method about 0.05%, assuming the same access conditions. Actual math, animation, physics, allocation and memory/cache behavior require their own measurements. Avoid weakening normal object lifetime to save sub-nanosecond costs by default; use explicit operation-level borrows or data-oriented value loops when a measured dense loop warrants it. Debug bulk getter loops can still be expensive.


## Nonempty API contracts

Successful creation/insertion APIs use SharedRef: MakeShared<T>, Scene.CreateActor<T>,
Actor.AddComponent<T> and Panel.AddChild. Creation failure throws; none returns an empty
result. Panel.AddChild accepts a SharedRef and retains it without consuming the caller.
Object.Destroy can still invalidate these references later. Nullable queries (GetComponent,
WeakPtr.Lock, Engine.GetScene after shutdown), detachment that may fail, registry holes and
resettable lifecycle storage retain SharedPtr. Convert a nullable value with AsRef only
when the caller requires a live nonempty object; convert a Ref with AsPtr or its implicit
Ptr conversion when nullable storage is needed.

Retain an existing borrowed object through Object.AsRef, preserving its static/const type.
GetActorReference, GetComponentReference and GetChildReference have been removed rather
than duplicating that operation. Parent membership is a separate ContainsActor/ContainsComponent
query; indexed child access remains GetChild. Tests exercise these production contracts
without requiring extra public rewrapping helpers.


Validation for the nonempty API transition: the shared native runtime suite passes in
Windows and Linux Debug/Release; generated constructor/lease bindings pass in Windows
Debug/Release. Actual EditorEngine Debug targets build on both platforms. GCC ASan/UBSan
and leak detection pass the Scene, Component, ObjectLifetime and Widget standalone probes.
No source membership changed, so editing project regeneration was unnecessary.
