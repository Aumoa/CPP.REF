# Native and Managed Bindings Plan

Status: stage 1 implemented (managed project foundation, public mapping declarations and target build integration). The opt-in native reference-lifetime foundation in stage 2 is implemented (see [Object reference lifetime](ObjectLifetime.md)); native Scene/Actor/Component and Widget-tree ownership migration is implemented; C# class identities and explicit manual type mappings are implemented. Generated parameterless Object construction, wrapper retention, deferred finalizer releases and native constructor errors are implemented through an explicitly initialized ABI session. Minimal desktop runtime hosting and public instance method bindings with int/float/bool, explicitly mapped values and Object shared references are implemented; richer callable signatures remain planned. Native lifetime contracts remain authoritative; targets declaring scriptEntryPoint initialize .NET and run their C# startup through Launch. See Docs/BuildTool.md for available APIs and paths.

## Reflected enums

Mark a namespace-level scoped enum with `LIBEENUM()` to generate its public
C# enum in the owning module's Script assembly. The declaration needs
`ReflectionMacros.h` and has no `GENERATED_BODY()`. Use `int` (the scoped-enum
default) or an `int8_t` through `uint64_t` fixed-width underlying type.
HeaderTool supports implicit values, signed integer literals and aliases of
earlier members. Other initializer expressions produce a source diagnostic.
Native compilation checks the generated values, width and signedness against
the C++ declaration.

Enums are available in `LIBEFUNCTION` parameters, results, accessor properties
and supported virtual callbacks, and in reflected `LIBESTRUCT` fields. The wire
uses the underlying integer and preserves unnamed values. Generated bindings
infer the owning Script assembly reference. An explicit rules mapping still
takes precedence over generation.

## Reflected value structs

`LIBESTRUCT()` defines a copyable value type, independent of Object identity:

```cpp
LIBESTRUCT()
struct Options
{
    GENERATED_BODY()

    LIBEPROPERTY()
    float Weight = 1;

    LIBEPROPERTY()
    Vector3f Offset;

    int NativeCache = 0;
};
```

Include the matching generated header last, without an intervening blank line.
HeaderTool generates nonvirtual StaticType/GetType and Serialize/StaticArchiveSchema.
Type.IsValueType is true; it has no Object creation callback or wrapper lease.
The Script assembly gets a partial C# struct with only annotated fields, preserving
public/private accessibility. Protected native fields are private in the non-inheriting
C# value. Native and C# partial code may provide their own methods.

Generated wire converters copy annotated fields in declaration order into fixed
32-bit slots. They never memcpy the native struct itself. Native alignment, padding
and unmarked fields do not affect this layout. Private fields are accessible through
a generated native friend and the C# partial type. Recursive by-value layouts are
diagnosed. Manual type mappings retain precedence over automatic struct bindings.

Supported fields are fixed-width primitives, LIBEENUM values, nested LIBESTRUCT values and explicit
unmanaged bidirectional value mappings, including numerics. Bool occupies a slot
but retains its declared field representation. Native wire size assertions and
one-time managed field-wire size checks guard public converter contracts.
Resource-owning/scoped or return-only mappings such as String/ScriptText are not
accepted as fields yet: generation fails rather than copying pointers or skipping
an annotated field. Struct inheritance, template expansion and LIBEFUNCTION receivers
on structs are outside this initial implementation. Ordinary native methods remain usable.

Automatically generated structs work in existing LIBEFUNCTION value/const-reference
parameters, results, accessor properties and supported virtual callbacks. Module
references and mapping inputs follow the same dependency rules as manual values.
An incoming value constructs a native value normally, then assigns annotated fields;
unmarked native data receives native defaults. It does not preserve hidden state from
a previously returned value. C# default/new structs use C# zero initialization;
arbitrary C++ initializer expressions are not evaluated in C#.

Camera uses this path and its Projection field uses the generated CameraProjection
enum. CameraComponent.Camera uses value semantics, so edits require assignment back:

```csharp
var camera = component.Camera;
camera.Projection = CameraProjection.Orthographic;
camera.VerticalFovRadians = 1.2f;
component.Camera = camera;
```

## Native virtual calls to managed overrides

ABI 8 adds generated native proxy construction and synchronous managed callbacks.
An authored C# subclass of an automatically generated class can override its public
`LIBEFUNCTION()` virtual methods with int/float/bool and explicitly mapped value
parameters/results (plus void results). Mapped inputs may be values or const references,
according to their public mapping Forms. The native class must be non-final and expose
at least one supported virtual method, directly or through reflected inheritance. Effective virtual slots are collected
across modules; annotated native overrides become CLR overrides rather than new virtual
slots. Accessor properties, Object parameters/results, final methods and
noexcept methods are not callback-enabled. They retain their ordinary native-call bindings.
Annotate native overrides too when changing qualifiers such as final/noexcept or completing
a reflected pure virtual method: the bounded parser does not inspect unmarked declarations.
Inherited reflected virtual overload families are diagnosed rather than generating ambiguous base calls.

Generated C++ subclasses override the supported methods and forward through a versioned
callback table. Normal native objects retain normal C++ dispatch. The generated C#
dispatcher invokes the CLR virtual member, including further C# inheritance. Calling
the generated method with C# `base` selects the effective qualified native implementation and
does not recursively redispatch into C#. A pure virtual method has no native base body;
attempting that base call produces a native error. Native abstractness and constructor
accessibility still use compiler traits when constructing the generated proxy.
Descriptors for earlier annotated overrides retain their own native ancestor body, so
an explicit `base` call in an authored partial wrapper does not jump back to a derived
native implementation. Pure ancestor descriptors retain the no-base-body error as well.

Value callbacks reuse the ordinary function binding's public converters, wire sizes,
layout checks and 32-bit slots. C++ encodes callback arguments with NativeToBoundary;
C# decodes them with ManagedFromBoundary before invoking the override. C# encodes its
result with ManagedToBoundary and C++ decodes it with NativeFromBoundary. These are
explicit conversions, not native/managed layout reinterpretation. Mixed arguments use
their wire word counts, and temporary buffers remain stack-based. Generated C# base
calls use the same mapped native-base path; inherited native proxies include the mapping
headers and size checks even when their own class declares no mapped methods. Converter
exceptions follow the existing original-exception token protocol. The native call borrow
continues through result conversion, including when an override destroys its receiver.
No Object ABI version change is required.

Scene.CreateActor(System.Type)/CreateActor<T>() and Actor.AddComponent(System.Type)/
AddComponent<T>() also construct C# subclasses. Exact registered types keep using native
runtime-Type construction. A C# subtype uses a public parameterless CLR constructor and
is attached only after it returns, through Scene.AddActor or Actor.AttachComponent.
Failed attachment disposes/destroys the new script object; constructors run detached.
These attachment APIs reject an object that already has an owner. Native APIs retain
their existing CreateActor/AddComponent/GetComponent overloads; CreateNativeActor,
AddNativeComponent and GetNativeComponent provide the generated native-only paths.

NativeObjectRuntime.GetMappedType returns the closest declared native base; it does not
create synthetic native Type metadata for a CLR subtype. TypeBinding still requires exact
registered types. NativeObjectRuntime.CreateInstance runs the public CLR constructor and
rethrows its original exception. Script-aware GetComponent(Type)/GetComponent<T>() queries
native-base candidates in slot order and checks CLR assignability. FindNextComponent uses
the previous component's slot to continue, avoiding a rescan from the first slot. Ordinary
native-type queries retain their single native lookup. Native identity remains the mapped
native type, while the live wrapper preserves the actual CLR subclass and override state.

Actor.Tick and Component.Tick are callback-enabled; TickEnabled remains false by default.
Scene.Tick supplies deltaTime in seconds and preserves its existing snapshot, invalidation
and exception-unwinding rules. For example, authored Script code can use:

```csharp
public sealed class MovingActor : libe.Actor
{
    public override void Tick(float deltaTime)
    {
        base.Tick(deltaTime);
        // Update game state using elapsed seconds.
    }
}
```

```csharp
// During script setup, with a live Scene:
var actor = scene.CreateActor<MovingActor>();
actor.TickEnabled = true;
```

Each peer has a weak reference to its CLR receiver. An owner-thread reference-count
observer roots that receiver while native strong references exceed the wrapper's one
lease, and drops the root on invalidation or when that lease is the only strong owner.
The callback context itself does not permanently root the receiver. Thus detached
objects remain finalizable and native-owned objects retain their C# state and overrides.
Foreign/finalizer releases keep using the existing owner-thread collection queue.
Explicit Dispose on a C# subclass also destroys its native instance, even when native
owners remain; ordinary registered wrappers still only release their own lease.
The finalizer never calls thread-affine Destroy. Shutdown detaches all peer contexts
before releasing session leases; surviving native proxies use their native fallback.
As with all reference counting, arbitrary cycles among user-owned objects are not
collected automatically. Native WeakPtr promotion after the CLR receiver has already
been collected cannot restore that receiver; a callback then reports a disposed receiver.

Every reverse ABI entry catches exceptions. Managed failures retain ExceptionDispatchInfo
in per-failure owned GCHandle tokens carried by native ManagedException. Returning to
C# rethrows the original managed exception instance; returning a current-session
NativeException through a callback rethrows its original std::exception_ptr in C++.
Nested calls have independent tokens. No CLR or C++ exception unwinds across the ABI.
Retained native exceptions and callback tokens must be released before unloading their
managed code. Async callbacks and callbacks on foreign threads remain unsupported.

Validation completed on 2026-11-26: Windows passed 56 selected lifetime, managed model, hosting,
binding and inheritance-diagnostic checks, plus HeaderTool's 53 tests. Windows and WSL
Linux passed the shared-runtime and generated-object fixtures in Debug and Release;
Linux also passed both new inheritance diagnostics. Coverage includes inherited and
multi-level CLR overrides, effective native base bodies (including an unmarked ordinary
native override), no-override fallback, script Actor/Component construction and subtype
queries, Tick enablement/deltaTime, original constructor/callback exception identity,
native-owner rooting, detached finalization, explicit Dispose and destruction during a
Tick. Existing native-origin exception/reentrancy checks also pass. Both actual EditorEngine
Debug targets build; Windows Visual Studio and Linux VS Code editing projects were
regenerated. These are CPU/build validations, not GUI or performance measurements.

On 2026-11-27, the ObjectBinding fixture also passed Debug and Release on macOS arm64
using Apple Clang and a test-only dynamic library. This covers the same generated object,
callback, exception and lifetime fixture exercised on Windows and Linux.

The expanded value-callback fixture passed Debug and Release on Windows x64, WSL Linux
x64 and macOS arm64 on 2026-11-27. It covers Vector3f, Quaternionf, Transformf, mixed
primitive/mapped inputs, mapped void callbacks, cross-module native overrides and C#
base calls, a user-defined 64-byte-aligned native value with a differently ordered 8-byte
wire, failures in all four conversion directions, original managed exception identity,
and receiver destruction before mapped result conversion.

## Typed scene events from C++ to C#

A game can publish small state changes from native code to script Actors on
the same scene's owner thread. Keep the decision to send, text and UI in the
game. This is a synchronous, one-way call within one process.

Put a shared contract in the game project, for example `Source/Events.json`.

```json
{
  "Progress": {
    "Count": "int",
    "Ratio": "float",
    "Ready": "bool"
  }
}
```

Set `SceneEventContract = "../Events.json",` in each participating
`ModuleDefinition` when the modules are direct children of `Source/`.
Paths are relative to the rule directory. Both modules depend on
`libe.Engine`. The script module needs `PublicDependencies = ["libe.Engine"]`
and `ManagedReferences = ["libe.Engine"]`. It can contain just the rule and
`Scripts/*.cs`. Keep the modules independent and include both in the
[reloadable editor and player targets](NativeBuild.md#reload-a-c-game-module-in-the-editor).
Regenerate editing projects after changing rules. Rebuild the editor host
once when adopting the new Actor bindings.

BuildTool emits a private header for a module with native sources and C#
records for a managed pair with authored scripts. Use a single script module
for the receiver types. Regeneration is part of direct builds and refresh.
There is no JSON parsing during Play.

```cpp
#include "Scene.h"
#include "SceneEvents.generated.h"

std::size_t ReportProgress(libe::Scene& scene, int count, float ratio)
{
    return scene.Publish(libe::events::Progress
    {
        .Count = count,
        .Ratio = ratio,
        .Ready = ratio >= 1.0f,
    });
}
```

```csharp
using libe;
using libe.Events;

public sealed class ProgressDisplay : SceneEventActor
{
    public override void BeginPlay()
    {
        Listen<Progress>(ShowProgress);
    }

    private void ShowProgress(Progress value)
    {
        Name = value.Ready ? "Ready" : $"{value.Count} items";
    }
}
```

- Register once per event and Actor in `BeginPlay`. Publish after receivers
  have begun Play. Earlier events are not queued. The return value counts
  active listeners invoked. An empty channel returns zero. Handler exceptions
  propagate synchronously and stop dispatch.
- Scene holds weak Actor references. Each Actor owns its handlers. Stop clears
  channels before ending actors. Override `OnEndPlay` for script cleanup.
  A fresh Play registers again. No static registry holds game types or delegates.
- Use distinct PascalCase identifiers and nonempty ordered field lists.
  Each int, float or bool takes one 32-bit word. Payloads are copied by the
  managed callback bridge. Prefer small, infrequent changes. Strings, object
  references, collections and return messages are outside this contract.
- The event name selects the channel. A separate schema fingerprint covers
  the wire version, event name, ordered field names and types. Each uses
  31 bits from SHA-256. Incompatible fingerprints for an existing channel
  fail before callback dispatch. Renaming an event creates a different
  channel. Stop and rebuild both sides together after changing a contract.
  `RegisterSceneEvent` and `DeliverSceneEvent` are binding infrastructure.
  Use the typed methods above in gameplay code.

## Scope and project model

C++ owns the engine core and C# provides the scripting layer. `GenerateBindings` has been removed. Do not replace it with another per-module opt-in switch for automatic managed project eligibility.

CoreObject itself and every engine or game module that directly or transitively depends on CoreObject receive a generated C# project paired with their native editing project. Managed project creation does not require reflected declarations or generated binding members. Other native modules do not automatically receive managed projects.

CoreObject is the sole naming/placement exception: its managed pair is C# Core. C# Core contains hand-written Object, Vector3f, Quaternionf and other common value types, shared binding APIs, and generated managed code belonging to CoreObject. Native Numerics remains independent of CoreObject and has no separate managed pair merely to provide these value types. Native module identity, reflection Assembly identity, managed assembly identity and native binary layout are distinct concepts.

Each managed project compiles authored C# and generated C# into one assembly. Generated classes should allow ordinary partial-class extensions where appropriate. Track authored C# and mapping definitions with their owning engine or game sources; do not create a hand-maintained Source/Bindings tree. Stage 1 uses Rules-owned module-relative ScriptsPath (default Scripts, extended with Add and frozen after evaluation), ManagedReferences by native owner ID and BindingMappings declarations. CoreObject authors C# under Scripts/. C# Core is libe.Core; other managed assembly names match their module IDs. Display names append .Script.

Generate binding output beneath the owning project's Artifacts/Generated/Bindings, partitioned by target, platform, architecture and configuration. Generated managed project files use a configuration-independent Projects/<Module> sibling within the target/platform/architecture partition so one IDE project supports both configurations; generated C# remains configuration-specific. Separate Native and Managed outputs where applicable. Generated project membership may reference authored sources elsewhere; physical colocation is not required. Keep all generated projects and code out of Git. This bindings-project location refines the general Artifacts/Projects policy; native editing projects remain there.

Place managed pairs beside their native owners in the existing Runtime/Editor solution categories. A target build includes all its managed pairs and required managed dependencies through BuildTool orchestration. It compiles directly with Roslyn from the evaluated model without requiring or generating IDE project files; only necessary generated binding inputs are prepared. Ready managed work shares the shader/native scheduler without waiting for an unrelated phase. Do not schedule duplicate whole-target builds through both halves of a pair. Managed dependency references must follow actual managed API/implementation requirements; they need not blindly mirror every native dependency. Validate missing references and preserve Runtime/Editor and Engine/Game ownership restrictions.

## Hand-written C# Core types

C# Core (`libe.Core`, generated editing project `libe.Core.Script.csproj`) owns authored types under `Source/Runtime/CoreObject/Scripts/`, in the `libe` namespace. C# namespaces otherwise use PascalCase; only the engine `libe` name is a lowercase exception. Generated Script projects set their root namespace to `libe` for new IDE items. Every generated Script project's shared compilation defaults include `global using Object = global::libe.Object;`, for both direct Roslyn builds and IDE projects. Use `System.Object` explicitly when that CLR type is intended.

The authored types are:

- `Object`: abstract partial inheritance root. A generated constructor forwards its native type name through protected constructors to `Object(string nativeType)`, which creates one native instance. `IsAlive`, static `Destroy(Object)` and `Dispose()` expose the implemented lifetime contract below. The protected parameterless constructor remains managed-only for hand-written CLR types. `System.Object.GetType()` retains its CLR meaning. Existing native results are wrapped through registered factories and a session-local weak identity registry.
- `Vector2f`, `Vector3f`, `Vector4f`: mutable component values, bounds-checked indexers, arithmetic, dot/cross products, norms, normalization and approximate comparison.
- `Quaternionf`: imaginary vector plus W, normalization, conjugation/inversion, axis-angle in radians and Hamilton multiplication (right rotation first).
- `Matrix2x2f`, `Matrix3x2f`, `Matrix3x3f`, `Matrix4x4f`: row-major values with named rows, checked element access, row-vector multiplication, identity and approximate comparison. Square matrices support transpose and pivoted inversion; 4x4 also supports affine TRS construction and point/direction transforms. This is an initial useful subset of native Matrix APIs, not complete API parity.
- `Transformf`: position/rotation/scale, affine matrix and forward/inverse point/vector transformations; scale, rotation, then translation. Nonuniform composition is not represented as a TRS.

Value types use sequential 4-byte packing and contain no managed references or arrays. Tests fix managed sizes and field offsets; this does not authorize blindly reinterpreting a native SIMD/template type. The explicit wire conversions below establish the supported value-call boundary. CoreObject registers Object and String as type identities, and the implemented numerics with real value converters, through the public BindingMappings in its Rules. Math executes entirely in managed code, without a native call per operation. Normalization rejects zero/non-finite norms, vector division rejects zero, and inversion rejects singular/non-finite or unrepresentable results. Exception classes are ordinary .NET arithmetic/argument exceptions; floating point results need not be bit-identical across languages/toolchains.

`new Quaternionf()`, `new Transformf()` and their `Identity()` methods produce identity values. CLR `default(T)`, zeroed arrays and uninitialized fields always contain zero bits and bypass struct constructors; a default quaternion/transform is therefore not an identity rotation/transform. Initialize these values explicitly before rotating or transforming. Vector/matrix defaults are zero, and matrix identity is explicit. Equality compares float components exactly (including IEEE NaN behavior), while `NearlyEquals` uses an absolute epsilon. Use `System.String` for managed UTF-16 text; do not introduce a redundant managed String wrapper. Native string transfer still needs explicit length/lifetime handling in the future bridge.

## Public manual type mapping

Both engine and user code must be able to declare manual mappings through a public, tracked build definition mechanism. Prefer typed Rules declarations referring to ordinary authored C++/C# conversion implementations. Stage 1 exposes BindingTypeMapping through ModuleDefinition.BindingMappings; never hide standard mappings in a generator-only table. Type identity is consumed by the class generator; complete value conversion declarations are also consumed by callable bindings.

A type-only mapping identifies NativeType, ManagedType, ProviderModule and NativeHeader, with optional tracked InputFiles. Boundary representations, conversion functions in both directions, supported parameter/return forms, ownership and temporary-resource cleanup are optional as one complete conversion declaration; partial conversion declarations are rejected. Value conversions additionally declare BoundarySize in bytes. Validate duplicate registrations, unresolved providers and unsupported signatures with source diagnostics. Mapping dependencies are explicit build inputs and participate in generation invalidation.

Hand-written Object and numerics use this same mechanism. A compatible value layout may permit direct transfer, but do not assume that native SIMD alignment, padding or template representation matches a managed struct. Define and verify the boundary layout first. Strings require explicit UTF-16 length/lifetime handling and preservation of embedded nulls and unpaired surrogates.

HeaderTool generates metadata, C# classes, value structs and enums, parameterless Object constructor bindings, and the LIBEFUNCTION signatures described below. LIBEPROPERTY generates native field serialization and exposes reflected struct fields in C#. Diagnose unsupported forms with source context. Object remains the hand-maintained reflection-root exception.

## Generated C# class identities

BuildTool evaluates reflected public and private headers through HeaderTool, then asks its C# generator to write one deterministic `.g.cs` per reflected header beneath each managed pair and configuration. For example, `Public/Actor.h` produces `Headers/Public/Actor.g.cs`; module-relative directories distinguish public/private/nested headers, and all generated classes in one header share its output file. A header containing only manually mapped types needs no automatic class file.

ModuleIdentity.g.cs, CompilationDefaults.g.cs, ApplicationEntry.g.cs and BindingMappings.json retain their module/target-wide roles and locations. The Headers subtree belongs exclusively to per-header generation: removed/renamed headers or removed reflected declarations delete their obsolete outputs without touching other generator inputs. The old ReflectedClasses.g.cs aggregate is deleted during generation. Conflicting output paths, such as Types.h and Types.hpp in the same directory, are diagnosed rather than overwritten.

Both editing-project generation and direct target builds use this path; csproj files are not required. Headers are read asynchronously with bounded module/header parallelism. A build refreshes its reflection snapshot and shares it between native metadata and both binding generators, including repeated builds after a header is renamed or removed. The parser still does not preprocess C++.

Each currently supported `LIBECLASS` becomes a public partial C# class, with its direct mapped base and native `final` represented as `sealed`. `LIBECLASS` on a native struct also represents a managed class; value-type markers are not implemented. Native `::` becomes `.`, the engine `libe` namespace is preserved, and other namespace/name segments start with an uppercase letter. Name collisions are diagnosed. Namespaces can instead be chosen explicitly through a manual mapping. Unmapped bases are errors rather than silently losing inheritance. The provider of a cross-module base must be a native dependency and is added to managed references automatically. There is no C++ using-declaration/alias or general semantic base lookup yet.

An explicit BindingMapping takes precedence over automatic class generation. CoreObject supplies `libe::Object` -> `libe.Object`, Vector2f/3f/4f, Quaternionf, the four implemented matrices, Transformf and `libe::String` -> `System.String`; all belong to the managed Core provider. These authored implementations are reused, not duplicated. Engine and game Rules can register the same type-only declarations:

```csharp
BindingMappings =
[
    new()
    {
        NativeType = "game::ActorBase",
        ManagedType = "Game.ActorBase",
        ProviderModule = "MyGame.Gameplay",
        NativeHeader = "ActorBase.h",
        InputFiles = ["Public/ActorBase.h", "Scripts/ActorBase.cs"],
    },
],
```

The compiler verifies that each manually mapped managed type exists in its declared provider or the target framework. The mapping manifest records manual identities and generated classes. Changed/deleted reflected declarations update or remove only the corresponding header-generated source; unchanged generation preserves timestamps and incremental builds remain current. Generated bases contribute real assembly build dependencies.

Object-derived generated classes also receive a public parameterless constructor and, when not sealed, a protected native-type forwarding constructor. The mapping for the hand-written root declares `IsObject = true`; generated descendants inherit that category through metadata. Manually mapped Object bases use the same flag and must implement a protected `string nativeType` constructor forwarding to Object. Other mapped values and unrelated reflected classes remain declaration-only. Automatic native factories are generated only for automatically generated Object classes; manual classes need their own construction support in a later extension.

## Minimal native constructor bindings

HeaderTool writes per-module `ObjectFactories.gen.cpp` below `<Configuration>/Native/<Module>/`. Each factory includes the declaring header in its own module's compile context, including Private headers, and calls `MakeShared<T>()`. A target-entry `TargetObjectBindings.gen.cpp` explicitly references those tables and exports `LibeGetObjectBindingApi`. BuildTool compiles these generated sources alongside reflection/native code and links the tables through the ordinary static archives. No per-module DLL assumption or dynamic static registration is used. Editing generation also refreshes the inputs, but actual builds do not require IDE files. Removed factories drop out of compilation and archives.

The exported function returns a versioned, sized C-compatible function table. The host passes its address to `NativeObjectRuntime.Initialize`; this establishes a single owner-thread session. The host must serialize initialization/shutdown and keep the native code loaded until session disposal has finished. Desktop Launch now invokes a generated managed entrypoint for targets declaring scriptEntryPoint; it opens this session before running authored startup code. CPU integration tests load one test-only native shared library to exercise the same generated tables; production module layout stays static.

After initialization, `new Actor()` creates one native Actor through the generated factory. Derived constructors forward the most-derived native type name without constructing native base objects separately. Factories use native compiler traits to reject abstract types, inaccessible constructors and classes requiring arguments with a native error; the parser does not infer C++ abstractness or constructor signatures. Constructor arguments, fields, native runtime property metadata, richer method signatures, managed callbacks, reflection lookup of existing native instances and general resource-owning conversions remain future work. A constructor without an initialized session fails explicitly.

Each wrapper privately owns a SafeHandle lease containing one native SharedPtr. `Dispose()` releases that wrapper's strong reference; it does not force native destruction if another native owner remains. `Object.Destroy(value)` invalidates the native object through its existing control block, independent of remaining references. After successful invalidation, Destroy calls Dispose() on the supplied wrapper, including derived cleanup and finalizer suppression. If the native object was already invalidated or there is no active lease, Destroy returns false without calling Dispose. Repeated Destroy/Dispose are harmless; IsAlive reports false after invalidation, disposal or session shutdown. Ordinary registered wrappers use weak session identity. Managed virtual peers additionally root their receiver while external native owners remain, as described above. The API does not expose raw Object pointers or permit adoption into a second reference group.

Object follows the extensible IDisposable pattern: public Dispose() calls protected virtual Dispose(bool disposing), then GC.SuppressFinalize(this) after successful cleanup; the Object finalizer calls Dispose(false) for wrappers abandoned without Dispose. The base implementation disposes its SafeHandle on both paths. SafeHandle already provided GC fallback and still guarantees one native release; adding the Object finalizer supplies the derived-wrapper cleanup hook without creating another native owner. Derived overrides must be idempotent, call base.Dispose(disposing), release managed resources only on the true path, and keep the false path nonthrowing and safe for partially constructed instances. Finalizer cleanup queues native release rather than accessing or destroying Object on the finalizer thread. Ordinary repeated Dispose may call an override again, so derived resources need their own idempotence just as the base SafeHandle has. Native invocation, IsAlive and Destroy keep the managed wrapper alive through their completion with GC.KeepAlive, including exceptional exits; SafeHandle retention alone does not keep its containing finalizable Object reachable. Dispose releases ownership for ordinary registered wrappers. For authored C# subclasses with managed virtual peers, explicit Dispose also forces native invalidation through the internal bridge without reentering the managed disposal hook; finalization only queues release.

In an active session on its owner thread, a bound instance call on a disposed wrapper throws `ObjectDisposedException` when acquiring the receiver's lease, before dispatching that call to native code. This applies to the wrapper passed to a successful `Object.Destroy(value)`. If a wrapper's lease is still open and native code rejects the receiver or an in-flight operation because the native object has been invalidated, the failure crosses the boundary as `NativeException`.

The low-level ABI trusts valid output pointers and live object/error leases supplied by the binding implementation; it does not validate arbitrary or stale handles with registry lookups. SafeHandle owns each lease and releases it exactly once, including repeated Dispose calls. The registry tracks outstanding leases for session shutdown only. Null wrappers and managed-only Object subclasses have no native lease, so Destroy returns false for them.

SafeHandle release from any thread queues a preallocated intrusive node atomically; it performs no allocation, Object access or reference-count change on the finalizer thread. `NativeObjectRuntime.Collect()` drains releases on the owner thread. Owner-thread explicit disposal also collects pending releases. The host must pump Collect while a session is active. Disposal on the owner thread drains pending releases and releases all remaining wrapper/error leases before marking the session inactive; surviving wrappers cannot call stale native pointers or revive in a later session. Native owners may still retain their own references.

Every construction/query/destruction ABI stub catches native failures and returns status plus an owned error lease. A NativeException copies the UTF-8 `what()` message (or a fallback) and retains the original `std::exception_ptr` through a SafeHandle token, collected on the native owner thread or at shutdown. Allocation failure during error capture returns a token-free failure and cannot unwind across the ABI. Nested managed/native callbacks and original-exception round trips use the ABI 8 peer protocol described above; constructor errors retain the same owned native token path.


## Minimal instance method bindings

Within an automatically generated Object-derived class, annotate a public instance declaration with an empty `LIBEFUNCTION()`:

```cpp
public:
    LIBEFUNCTION()
    bool SetEnabled(int index, float weight, bool enabled) noexcept;
```

HeaderTool records the function name, marker line, const qualification, return type and ordered parameter types/names. It uses the existing token stream and class access/scope tracking, skipping unmarked methods, comments and bodies. Both declarations and inline definitions are accepted. Supported parameter types are the C++ built-ins `int`, `float` and `bool`, passed by value; return types are those three plus `void`. Explicitly mapped value types are also supported as values/returns and as const-reference inputs when Forms allows them. Parameter names are preserved (and escaped for C# keywords); unnamed native parameters receive collision-free `argN` names. Top-level const value parameters and `(void)` empty lists are accepted; `const`, plain `noexcept`, native virtual/override/final and pure virtual declarations are accepted. Native virtual dispatch is preserved; supported managed virtual callbacks are described above. An explicitly typed member pointer selects the annotated const/non-const overload even when an unmarked overload exists.

Unmapped types/aliases, unsupported object ownership forms, pointer/array/mutable-reference parameters, reference returns, general default arguments, variadics, static/free functions, templates, ref qualifiers, conditional noexcept, non-public functions and multiple marked overloads of the same name are rejected with header/line diagnostics. ABI 11 supports native Task results and a trailing empty CancellationToken default as documented in [Tasks](Tasks.md#c-bindings). Markers outside reflected class scope and names conflicting with the implemented managed Object API are also diagnosed. Functions require Object ancestry. Manual type mappings still override the complete automatically generated class, including its members; this stage does not inject methods into manual types, but their declared value converters are used by generated callers. The parser still does not preprocess conditional declarations or perform complete C++ semantic analysis; the native compiler checks declaration validity.

The method is emitted into its existing per-header `.g.cs` beside the constructor. Module `ObjectFactories.gen.cpp` now also owns immutable method-signature/thunk tables. Target aggregation references those tables explicitly through the existing static-link build graph. NativeObjectApi version 7 separates ResolveMethod from InvokeMethod and provides GetInfo for object identity and ResolveType for runtime metadata. Calls use an argument word buffer and a variable-size result output buffer (the table is 104 bytes on supported 64-bit hosts); both sides validate the ABI header once at session initialization. No per-module P/Invoke library is required. Each function has a deterministic binding-specific mangled identifier: LibeFn_ followed by the full lowercase SHA-256 of its canonical qualified signature and consumed mapping contract IDs. This is independent of compiler-specific C++ symbol mangling, platform and table order. The canonical signature remains available for diagnostics.

Generated wrappers share one static NativeFunction descriptor per declaring function. Its first call in a session resolves the mangled name to an opaque pointer to an immutable native table entry. Subsequent calls pass that pointer directly, without string pinning, dictionary access or native table search. Resolution failures occur before argument-buffer reads and include the readable signature in NativeException.Data["NativeFunction"]. Failed resolution is not cached. A descriptor reconnects on first use in a new session; the owner-thread session gate and SafeHandle retention reject old wrappers before resolving or invoking. Native code must remain loaded through session disposal, as for the rest of the ABI. Handles are internal trusted binding inputs, not arbitrary user pointers or persistent cross-process IDs. Lazy connection avoids requiring unused functions during startup; this is not eager whole-target registration.

Raw method dispatch and lease conversion helpers are private to C# Core. Per-header generated files access them through file-local `UnsafeAccessor` declarations. Authored C# calls the typed wrappers, including when extending a generated type through a partial class or a derived class. The raw ABI consumes trusted generated pointers and leases.

The generator derives wire offsets, buffer sizes and descriptor counts from the same function signature. Void calls have zero result words. Debug C# Core compares both spans with the descriptor counts before pinning. Debug native thunks check the receiver with RTTI before decoding or dispatching to a proxy's native base. Use `DEBUG` and `LIBE_BUILD_DEBUG` for these checks. The native dispatch ABI still receives pointers without lengths, and optimized builds omit both diagnostics.

ABI 9 extends wrapper registration's existing `GetInfo` call with the expected native identity of the nearest generated CLR ancestor. Every configuration checks that identity while associating the wrapper with its lease, including authored constructors and factory adoption. An exact type match uses the name already read for the object catalog. A derived native type must name the generated ancestor in its reflected base chain. Session, thread and lease lifetime checks still run on every call.

The current ABI is 10. CreateManaged also receives the actual CLR full type name
and simple assembly name. During peer attachment CoreObject interns immutable
`ManagedTypeInfo` per identity in the current binding session and stores a shared
reference on Object. `Object.GetManagedType()` returns a borrowed const pointer
for authored C# subclasses, and null for native objects, including ordinary
generated CLR wrappers. Metadata exposes FullName, AssemblyName and the stable
`FullName, AssemblyName` qualified name. It contains no CLR handles or callbacks;
an Object retains its metadata after peer detach or session shutdown. The
session cache is cleared at shutdown; metadata pointers are not persistent IDs.
Consumers serialize the qualified name, not an address. There is no public
metadata setter, and `Object.GetType()` continues to report native reflection
metadata. This applies equally to Actor, Component, Widget and other Objects.

Scene serialization and PIE cloning query this common Object metadata instead
of an Actor-specific script field. The scene `script` representation remains
compatible. Scene loading constructs the requested CLR class through the
existing factory and receives its identity automatically; it does not overwrite
the native object's type identity. Script Component serialization is still
outside the currently supported scene format.

Primitive int/float/bool values occupy one 32-bit word each: int preserves its signed bits, float preserves IEEE-754 single bits, and bool is 0/1. Mapped values occupy ceil(BoundarySize / 4) words. Padding in the final word is not part of the wire value. Native reads/writes copy exactly the declared wire type size with memcpy into correctly aligned local values, rather than casting an unaligned word pointer to a native value. Void calls do not write a result and may pass a null result pointer. Float transfer does no arithmetic; a called function's own arithmetic follows its ordinary semantics.

C# uses stack spans for arguments/results and unmanaged wire copies without boxing or per-call argument arrays. It converts mapped parameters through ManagedToBoundary and results through ManagedFromBoundary. Native thunks apply NativeFromBoundary before invoking the typed method and NativeToBoundary before writing the result. Both compiler pipelines check the converter calls against their declared boundary types. Native boundary types must be trivial standard-layout values and satisfy a compile-time sizeof == BoundarySize assertion. Managed wire types must satisfy the unmanaged constraint; a generated file-local adapter validates their size on first use, not on every call. Matching field order/offsets and wire semantics remain the mapping author's explicit contract; equal sizes alone do not prove compatibility.

A callable mapping requires complete boundary type/converter declarations, a positive BoundarySize, Ownership.Value, the appropriate Forms.Value / Forms.ReadOnlyReference / Forms.ReturnValue bits, and no cleanup hooks. Borrowed/retained objects, mutable references and general resource-owning boundary cleanup are deliberately outside this value-call implementation. StringResult is a return-only consuming converter described below; it does not enable general cleanup hooks. Type-only mappings remain valid for identity/base generation and fail with header/line context only if used as function values. The native declaration module and ProviderModule must be native dependencies; BuildTool infers the managed provider reference and propagates mapping inputs. Authored C# still declares its own ManagedReferences when it directly uses other assemblies' types.

For example, CoreObject's existing public rule for Vector3f now includes:

```csharp
NativeType = "libe::Vector3f",
ManagedType = "libe.Vector3f",
ProviderModule = "libe.CoreObject",
NativeHeader = "NumericsBinding.h",
NativeBoundaryType = "libe::bindings::NumericValue<3>",
ManagedBoundaryType = "libe.Vector3f",
BoundarySize = 12,
NativeToBoundary = "libe::bindings::Vector3fToBoundary",
NativeFromBoundary = "libe::bindings::Vector3fFromBoundary",
ManagedToBoundary = "libe.NumericsBinding.ToBoundary",
ManagedFromBoundary = "libe.NumericsBinding.FromBoundary",
Ownership = BindingOwnership.Value,
Forms = BindingValueForms.Value | BindingValueForms.ReadOnlyReference | BindingValueForms.ReturnValue,
```

The rule also tracks the native/managed converter files through InputFiles. NativeHeader must expose the native wire type and converter declarations/definitions in the consuming module's include context; declare the corresponding native dependencies normally. Numeric wire values are explicit arrays of float components, independent of native SIMD size/alignment. Vector2f/3f/4f, Colorf, Quaternionf, Matrix2x2f/3x2f/3x3f/4x4f and Transformf use this same mechanism. Colors use RGBA without color-space conversion (see [Color values](Color.md)), quaternions use XYZW, matrices row-major rows, and transforms Position/Rotation/Scale. The C# numerical types already have the matching tested sequential representation, so their authored managed converters return identity copies. NumericsBinding.h remains in the independent Numerics module and introduces no CoreObject dependency.

The Object helper retains the session gate, owner/session checks, SafeHandle retention and active native borrow through native conversion, invocation and result conversion. Native converter exceptions use the owned native-error-token path; managed converter failures remain ordinary managed exceptions. Self-destruction cannot free the receiver during return conversion. Function keys include the qualified signature and consumed mapping declaration contract IDs (including boundary types and size), rejecting incompatible declarations before reading buffers. Generated receivers/buffer lengths remain trusted; arbitrary handles or mismatched receiver keys are not dynamically type-checked. An author changing wire semantics without changing its size must keep both sides consistent, or version the boundary type/declaration. Type/Assembly method enumeration remains unimplemented; supported managed virtual overrides are described above.

Engine exposes MoveWorld(const Vector3f&) and Actor.SetTransform(const Transformf&) as real mapped-input APIs, alongside the scalar TickEnabled properties. Editor startup exercises SetTransform. Windows/Linux Debug/Release CPU checks cover all authored numeric aliases, mixed primitive/mapped parameters, const-reference inputs, component bits, default/zero transforms, exceptions and self-destroying return values. An independent user Rules fixture maps a 64-byte-aligned native payload to a differently ordered 8-byte wire, verifies provider reference inference and all four converters, and tests managed/native input/output conversion failures. Generation tests diagnose absent/incomplete/type-only mappings, missing size/forms and resource cleanup declarations. Size equality checks supplement, rather than replace, round-trip field tests.

## Function attributes

`LIBEFUNCTION()` exposes an ordinary C# method under its native name. Each
optional attribute is either a bare flag, such as `Property`, or a
`Key=Value` pair. Separate attributes with commas. HeaderTool rejects unknown
or duplicate attributes and validates the expected value form.

`LIBEFUNCTION(Name=GetTransform)` exposes a native adapter such as
`GetScriptTransform()` as the C# method `GetTransform()`. `Name` takes one
unquoted identifier and affects only the generated C# API. Native calls
retain their native names and binding keys. A reflected C++ override inherits
the exposed name of its overridable C# base method.

## Accessor properties

Use the `Property` flag to group accessor functions into a C# property.
`LIBEFUNCTION(Property, Name=Name)` explicitly sets the property name when a
native binding adapter has a different suffix. For example,
`GetScriptName()` returning String and `SetScriptName(const ScriptText&)` both
use this annotation to produce `string Name { get; set; }`. Accessor shape,
type matching, visibility and conflict checks still apply. `LIBEPROPERTY()`
marks serializable fields independently. Prefer properties for ordinary state
access; keep actions, searches with arguments and lifecycle callbacks as methods.
Actor exposes Name, Transform, OwningScene and GameViewport; Scene and Component
also expose GameViewport, and TextBlock exposes Text. Transform is a value
snapshot in C#: edit a local copy and assign the complete value back.

```cpp
protected:
    LIBEFUNCTION(Property)
    bool IsActiveSelf() const;

public:
    LIBEFUNCTION(Property)
    void SetActiveSelf(bool value);
```

This produces a single C# property with a protected getter and public setter:

```csharp
public bool ActiveSelf
{
    protected get
    {
        return InvokePropertyGet_ActiveSelf();
    }
    set
    {
        InvokePropertySet_ActiveSelf(value);
    }
}
```

The private generated helpers use the existing function-call bridge. A zero-parameter non-void GetName() is a getter; IsName() additionally requires managed bool. A one-parameter void SetName(value) is a setter. The name is the exact nonempty suffix after Is/Get/Set unless the marker supplies an explicit identifier. Only explicitly flagged functions declared in the same native class are grouped; inherited properties remain ordinary inherited CLR members, and unmarked functions are not inferred into a property. A read-only or write-only property is valid. Accessors do not also become public method bindings.

Getter/setter managed types must match after resolving public value mappings (including canonical primitive aliases). The property uses the more accessible of private/protected/public; the more restrictive accessor carries its own modifier. For equal access levels or a single accessor, the property alone carries that access. Thus private/private stays a private property, protected-only getters stay protected, and protected-get/public-set becomes public with protected get. No accessibility is widened. Ordinary non-public LIBEFUNCTION() calls remain unsupported.

Generated .generated.h bodies friend a uniquely named per-type access struct. Its generated module thunk takes the exact typed native member pointer, enabling private/protected calls without making the authored functions public or bypassing the C++ access rules. The existing value converters, native virtual dispatch, owner-thread session, active-call borrow and exception protocol remain in force; no new runtime access checks or ABI version are required. The emitted C# properties are nonvirtual; managed overrides/callbacks and native Type property enumeration remain future work.

Ambiguous IsName/GetName getters, duplicate setters, mismatched types, invalid accessor signatures/flags and own-class member/Object API name conflicts are diagnosed with header/line context rather than selecting a getter arbitrarily. C# compilation diagnoses collisions with separately authored partial members. Actor and Component expose TickEnabled through this flag, and editor startup now uses actor.TickEnabled assignment/read syntax.

CPU integration checks cover all nine getter/setter visibility pairs, six single-accessor visibility combinations, protected Is getters called from an authored managed derived partial class, a mapped Vector3f property with protected setter, hidden original method names and actual private/protected C++ invocation. Parser/generation tests cover naming and invalid/ambiguous declarations. These are binding properties, not field serialization or a native runtime reflection member API.

## Desktop managed startup

An executable Target may declare `"scriptEntryPoint": "libe.EditorStartup"`. This identifies a public static C# type in its entry Script assembly with `public static void Start()`. The target must have an entry Script pair and depend on `libe.ManagedHost` (Launch publicly supplies that dependency). This option selects product startup behavior; it does not control automatic pair/binding eligibility. Targets without it retain native-only Launch behavior. Missing types, inaccessible methods and incorrect signatures are diagnosed by ordinary compilation of the generated entrypoint.

BuildTool generates `libe.Generated.ApplicationEntry.Run` into that Script assembly. Managed compilation emits the matching `.runtimeconfig.json` for Microsoft.NETCore.App 11.0.0 with LatestPatch roll-forward. The entry assembly's existing `.deps.json` resolves its declared managed dependencies. A separately cached Stage action copies nethost from the installed matching .NET 11 host pack beside the executable. These outputs are required by direct target builds and do not require a solution or csproj. Removing a runtimeconfig or staged library invalidates the appropriate action.

`ManagedHost` uses the unmodified .NET 11 hosting headers in ThirdParty.DotNetHost. PlatformLibrary wraps the platform loader. Nethost locates hostfxr; on Unix, an installed `~/.dotnet` .NET 11 runtime is considered before global discovery unless DOTNET_ROOT/DOTNET_ROOT_X64 selects a location. The resolved install root is also passed to hostfxr initialization. An installed .NET 11 runtime remains necessary; this is not a self-contained runtime package. Native library and managed output discovery is relative to the executable, independent of the working directory. The hostfxr loader reference is deliberately kept for process lifetime because CLR native libraries cannot be unloaded safely.

The synchronous path is native Launch -> hostfxr -> generated C# entrypoint -> ScriptApplication -> authored Start -> native engine loop. ScriptApplication opens the Object binding session around startup and the whole loop. Launch collects pending native leases after each completed active frame. Session disposal releases remaining wrappers/errors on the owner thread before the Engine RAII destructor shuts down graphics and windows. The CLR and engine bindings live for the host process. The editor can load a [configured C# game module](NativeBuild.md#reload-a-c-game-module-in-the-editor) into collectible contexts for Edit refresh and each Play session.

The editor's authored `Scripts/EditorStartup.cs` creates and disposes a generated Actor and logs `Managed startup: created libe.Actor.` and exercises its bound SetTransform, TickEnabled property and ClearComponents() before opening the window. Its Rules explicitly reference the Engine managed assembly. This is a detached constructor proof, not scene insertion or gameplay scripting.

Both foreign entry stubs catch language exceptions. Native engine failures are retained as std::exception_ptr in the Launch call scope and rethrown after the managed session has closed. Managed startup failures return a bounded, null-terminated UTF-8 diagnostic and failure status; failure reporting is guarded too. This initial host does not preserve managed exception identity through nested round trips, expose arbitrary callbacks, or implement the full owned managed-error-token protocol described below. Those contracts remain future work; no exception is permitted to unwind through the foreign ABI.

## Managed logging

NativeObjectApi ABI 12 appends WriteLog to the ABI 11 table. Rebuild both
sides together. The caller passes a 32-bit level (0 for Info, 1 for Warning,
2 for Error), then message and category as pairs of UTF-16 pointers and
32-bit code unit counts. The native call copies both views synchronously.
No Object handle, virtual callback or managed reference crosses this boundary.

The managed runtime publishes the writer after Start succeeds. Disposal
detaches it and drains in-flight writers before the host can unload the
native API. Worker threads use a separate lock so logging can complete
while a managed callback holds the object session gate. Calls outside
an active session throw InvalidOperationException. See [logging and the
editor Console](PlatformBootstrap.md#logging-and-the-editor-console).

## Object lifetime

Use a separate reference control block, provisionally named ObjectReferencer, and engine SharedPtr<T>/WeakPtr<T> handles. Object refers to its control block, but the control block must outlive the Object whenever native handles or managed wrappers remain. It records strong references, control-block retention, object state and destruction information.

A native SharedPtr owns one strong reference. Each C# wrapper owns one strong native reference, released once when the wrapper is released; copying a C# variable does not add another native reference. Ordinary last-strong-reference release destroys the object. Explicit Object.Destroy invalidates and destroys the object regardless of outstanding strong references. Repeated destruction must be harmless and destruction must occur once.

Outstanding handles retain the control block after explicit destruction. SharedPtr validity checks report the destroyed state and checked dereference throws instead of using a stale object pointer. WeakPtr locking succeeds only for a live object and cannot resurrect it. The control block is freed only after all retaining handles are gone. Account for base-pointer adjustment when representing derived objects; a cached typed pointer is never sufficient proof of liveness.

Logical invalidation is immediate. Physical destruction may be deferred until active native/managed call borrows finish, so reentrant Destroy cannot free an object beneath an executing method. Initial Object access/destruction is confined to the owning thread; atomic counters alone do not make concurrent dereference and Destroy safe. Finalizer-originated last releases must not run thread-affine destruction on the GC finalizer thread. Specify the release queue and runtime-shutdown drain behavior during implementation.

Migrate current Scene/Actor, Actor/Component and Panel/Widget ownership deliberately, preserving immediate lookup invalidation and safe iteration. Define parent destruction and externally retained child behavior as part of that migration. Prefer strong ownership toward children and weak back-references; reference counting does not collect cycles. Existing generational identity handles do not become owning references automatically.

Preserve wrapper identity for the same live native object without permanently rooting every wrapper through strong GCHandles. Use weak wrapper lookup by default; managed-derived objects and callbacks need a separately reviewed retention contract. Explicit wrapper release is distinct from forced native Object.Destroy. C# inheritance callbacks and factories are later features, not implicit in the initial wrapper implementation.

## Boundary exceptions and hosting

Catch all supported language exceptions at every generated or hand-written interop entry stub. Return an explicit success/failure result and an owned error token through a defined C-compatible ABI; no C++ or CLR exception may unwind through the foreign runtime. Expected language exceptions are in scope, not recovery from memory corruption or arbitrary process faults.

Preserve managed exceptions using ExceptionDispatchInfo and native exceptions using std::exception_ptr. A foreign-origin exception is represented locally by NativeException in C# or ManagedException in C++. Returning it to its origin rethrows the original exception rather than replacing its type/message with another wrapper.

Required synchronous behavior includes C#[1] -> C++[2] -> C#[3]: an exception thrown at [3], left unhandled at [2], can be caught at [1] as its original managed type. Validate the symmetric native-origin path as well. Intentional replacement or handling by intermediate code follows that language's normal exception semantics.

Tokens belong to individual failures/call scopes, not one overwriteable thread-local last-error slot. Define ownership transfer and guaranteed release on handling, replacement, cancellation and shutdown. Token carriers must preserve original identity through repeated crossings. Support reentrancy without clobbering an outer failure. Allocation-failure reporting and cleanup paths must not allow a secondary exception to escape an ABI stub.

Do not add LIBEEXCEPTION initially. NativeException/ManagedException plus original-exception retention are sufficient; explicit cross-language exception-class mappings can be added later if needed. Keep native Object.GetType metadata access distinct from System.Object.GetType when defining the public managed API; exact naming is deferred.

Desktop startup initializes .NET, enters a managed entrypoint, then invokes the native engine through a checked synchronous boundary. Use hostfxr/nethost for the desktop host. The managed entrypoint itself and callbacks on other threads require boundary guards. Treat the proposed safe mode as a scoped interop exception protocol, not a memory-safety sandbox or one process-wide flag. Asynchronous failures require an explicit completion/Task protocol later and cannot be thrown into a caller that already returned.

A per-module managed assembly does not require a per-module native DLL. The current native graph uses static libraries. Choose and validate a native function-table/export resolution mechanism before real calls; do not assume that DllImport of each native module ID will work. Hosting, token handling and mapping ABI must remain independent of final product binary layout.

## Mobile boundary

Android/iOS implementation and detailed integration are outside the current work. Preserve the C++ core plus C# scripting model with authored C# compiled into the application before deployment; a Native AOT approach is acceptable where supported by the future target/toolchain. Do not promise arbitrary post-deployment C# compilation or dynamic assembly loading. Mobile-specific build, packaging, initialization and AOT registration paths are future work. hostfxr is the desktop initialization implementation, not a cross-platform requirement. Do not expand current implementation scope merely to add mobile infrastructure.

## Implementation sequence and acceptance

1. **Completed: managed project foundation and public mapping definitions**: remove GenerateBindings; derive automatic pairs; implement C# Core composition, authored/generated membership and dependency validation; expose pairs in editing solutions and integrate target-wide managed builds. Verify that tool bootstrap stays independent and regeneration is deterministic. Project generation alone does not imply a functioning runtime bridge.
2. Object lifetime foundation: **native foundation implemented** with MakeShared, ObjectReferencer, SharedPtr/WeakPtr and call borrows (see ObjectLifetime.md); Scene/Actor child registries, Panel/Widget trees and Engine-owned Scene/TextBlock have migrated, including direct Destroy notification, external strong reference access and operation pins. Widget RemoveChild is an explicit live detachment operation for reparenting; forced destruction invalidates the subtree. Verify final release, forced/double Destroy, stale/weak handles, reentrant active-call destruction, iteration/exception unwinding, thread-affine finalization and cleanup. Existing identity and lifecycle guarantees must not silently regress.
3. Minimal desktop host and manual boundary proof: **constructor bridge implemented** with explicit initialization and tested native creation/retention/release/forced Destroy/error tokens; minimal desktop hosting is also implemented. Next connect C# Core, Object and one value-type mapping through a selected ABI. Verify layout/conversions, wrapper identity/release, error-token cleanup, nested/reentrant calls, both original-exception round trips and shutdown. Start with synchronous calls; expand desktop validation across Windows, Linux and macOS as this path becomes available.
4. Automatic HeaderTool bindings: class identities and parameterless Object constructor bindings with mapped inheritance are implemented; public instance methods with primitive and explicitly mapped value parameters/results are implemented end to end; accessor properties are also implemented; next expand structures and enums incrementally with precise unsupported-input diagnostics. Validate user-declared manual mappings as well as engine mappings. Add C# inheritance/callbacks and asynchronous APIs only after their lifetime and exception protocols are specified.

Each stage is separately reviewable and committable. Regenerate editing projects when source membership or generation behavior changes. This plan does not authorize implementing all stages in one task.

## Constructor bridge validation

On 2026-11-21, Windows and WSL Linux passed Debug/Release CPU integration tests using generated classes across a public-base/private-derived module boundary. Checks cover one most-derived native construction, shared CLR identity, explicit release and forced/double Destroy, finalizer/foreign-thread queues, wrong-thread rejection, native constructor failures, abstract-constructor rejection, ABI mismatch, shutdown/restart with stale wrappers, unchanged factory timestamps and removed factories. Windows additionally passed the 78 selected build/generation/reflection/lifetime checks and HeaderTool's 11 tests; Linux passed the seven selected constructor/reflection/native-lifetime checks plus the final private-header constructor cases. Both actual EditorEngine Debug targets built, and Windows Visual Studio/Linux VS Code editing projects were regenerated. These are constructor/lifetime checks, not a proof of engine .NET hosting, callbacks, member APIs or GUI execution.

## Desktop host validation

On 2026-11-22, Windows passed 71 selected managed-build/generation/constructor/hosting checks. WSL Linux passed seven hosting/constructor checks, including real native-host execution in Debug and Release. The project-free hosting fixture uses a path containing spaces and Korean characters and an unrelated working directory. It verifies C# startup, a native instance retained through the native callback and destroyed on the owner thread at session shutdown, managed startup failure cleanup with UTF-8 diagnostics, no-op rebuilds, restoration of deleted nethost/runtimeconfig outputs and malformed/missing-host entrypoint diagnostics. Linux runtime selection was corrected for coexisting global .NET 9 and per-user .NET 11 installations.

Both actual Debug editors logged `Managed startup: created libe.Actor.` and passed visible triangle/FPS pixel, resize, suspend/restore, camera, idle-wait and normal-close probes. Windows Visual Studio and Linux VS Code editing projects were regenerated. These checks establish minimal desktop startup and constructor lifetime, not general member bindings, managed callbacks or nested original-exception transport.


## Object parameters and results

LIBEFUNCTION supports engine `SharedPtr<T>` and `SharedRef<T>` where T resolves to an
Object-derived reflected class or a public manual mapping with IsObject. The native class
mapping remains authoritative; no new per-module opt-in or hidden mapping table is used.

| Native spelling | C# spelling | Contract |
| --- | --- | --- |
| `SharedPtr<T>` | `T?` | Empty is null; a destroyed or disposed object is an error |
| `SharedRef<T>` | `T` | Null input is rejected; explicit native Destroy can still invalidate it |
| `const SharedPtr<T>&`, `const SharedRef<T>&` parameters | Same as above | Read-only handle borrow for the synchronous invocation |

These conversions work with ordinary functions, accessor properties, primitive arguments
and manual value converters. Object providers become managed references through the same
native dependency validation as value providers. Property getter/setter CLR types and
nullability must agree. Native/managed canonical object conversion identity contributes to
the mangled function key. Pointer-to-const objects are not exposed as mutable CLR wrappers.
WeakPtr, raw Object pointers/references, mutable/rvalue handle references, handle reference
returns, containers and arbitrary C++ templates remain unsupported and are diagnosed.

The wire value is an opaque session-owned lease, copied with pointer-sized memcpy through
two 32-bit slots on the currently supported 64-bit targets. It is never an Object address
or the in-memory layout of a smart pointer. Generated C# argument scopes retain SafeHandles
and keep their finalizable wrappers reachable. Native argument adapters acquire an adjusted
typed SharedPtr through RTTI and retain an ObjectBorrow through invocation and result encoding.
Thus explicit Destroy during a call invalidates the object immediately while physical memory
survives until the call borrows finish. Native result leases transfer ownership to the managed
receiver; cache reuse and failed wrapper construction release surplus leases. Invalid results
throw instead of silently becoming null. All native errors stay inside the existing owned-error
protocol; this does not add reverse managed callbacks or original-exception round trips.

GetInfo returns control-block identity plus immutable native/managed type names; the ABI's
ObjectInfo is 32 bytes on supported 64-bit targets. Identity is meaningful only within one
runtime session and while its leases retain the control block. The CLR registry uses weak
references, releases entries as wrapper handles close, and is cleared on shutdown. Returning
the same live object reuses its existing undisposed wrapper; a disposed or collected wrapper
can be recreated when another native owner remains. Session/owner checks reject stale-session
and foreign-thread arguments before using their leases. Session shutdown still drains all
native leases, including abandoned wrapper/error results.

Every generated class has a constructor taking NativeObjectReference that forwards through
its mapped base chain without constructing a native instance. Per-header module initializers
register wrapper factories. A native result's GetType metadata chooses its actual CLR wrapper,
including when the declared return type is a base. On a desktop cache miss, the runtime resolves
the mapped assembly in the Core assembly's load context, loads its module initializer and then
calls the registered factory. Target assemblies share the Core output directory; it is the
fallback search location when the normal context resolver has no CLR dependency edge. Assembly
resolution occurs only for an unregistered type, not every function invocation. Unreflected
native subclasses still report their nearest reflected ancestor; reflection conventions apply.
Registration follows the assembly load-context lifetime; hot reload is not implemented.

Manual Object mappings use the same public NativeType/ManagedType/ProviderModule/NativeHeader
and IsObject declarations. Their native GetType must identify the mapped type, normally through
LIBECLASS/GENERATED_BODY. The authored CLR proxy supplies a reference constructor and registers its
factory, for example:

```csharp
namespace Game;

public class Custom : global::libe.Object
{
    public Custom() : base("game::Custom")
    {
    }

    protected Custom(global::libe.NativeObjectReference reference) : base(reference)
    {
    }

    [global::System.Runtime.CompilerServices.ModuleInitializer]
    internal static void RegisterWrapper()
    {
        global::libe.NativeObjectRuntime.RegisterType(typeof(Custom), "game::Custom", static reference => new Custom(reference));
    }
}
```

The factory must consume its supplied reference once through the Object base constructor;
calling the ordinary native-construction constructor would create a second object and is
rejected. NativeObjectReference and NativeObjectArgument are generated-binding plumbing:
do not retain a reference token beyond the factory or copy an argument scope. No native
reference is adopted from a raw pointer. Native value-converter declarations remain separate
from Object lease ownership.

C++ function templates are not expanded automatically. Actor now exposes non-template
runtime-Type component APIs; authored C# AddComponent<T>/GetComponent<T> wrappers call their
generated bindings. Scene uses the same path for CreateActor(System.Type), with authored
CreateActor<T>() and default Actor convenience overloads. Scene.DestroyActor/Clear and
Actor.RemoveComponent use existing Object parameter bindings. See Components.md and Scene.md
for creation, lookup and lifetime contracts.


## Shared object binding validation

Windows passed the focused CoreScript/managed-model/object-binding checks (47 cases),
followed by the final expanded object argument/result fixture in both Debug and Release
and five native-host checks. WSL Linux passed 16 CoreScript/object-binding/native-host
cases, including real Debug/Release object exchange and loading an otherwise-unreferenced
wrapper module. HeaderTool passed 52 cases on both hosts. Integration coverage includes
null/required arguments, pointer/reference results and const-handle inputs, object accessor
properties, Root/base/derived identity, disposed-wrapper replacement without native
reconstruction, public manual factories, weak cache collection, argument GC/destruction,
invalid results and stale sessions. Tests extend the existing per-configuration native
fixture rather than creating one engine build for every scenario.

Both actual EditorEngine Debug targets build, including all eight managed assemblies.
Windows Visual Studio and Linux VS Code editing projects were regenerated. These are
CPU/hosting/build checks; no new GPU/window behavior or mobile integration is claimed.


## Runtime type arguments

ABI 7 adds ResolveType to the object catalog. Factories also expose their stable StaticType
getter; resolving metadata does not construct an Object. C# NativeObjectRuntime resolves
exact CLR types using dictionaries populated by generated module initializers. Automatic
wrapper registration supplies System.Type, native name and wrapper factory together. Public
manual IsObject mappings generate identity registration in their provider; an authored
factory uses the same RegisterType API. Repeating an identical identity is allowed, while
conflicting identities and duplicate factories are rejected. Root Object has a hand-written
bootstrap identity and fallback factory.

CoreObject publicly maps native const Type& to System.Type using TypeBinding.ToBoundary.
Actor's non-generic overloads accept System.Type, and generic wrappers simply pass typeof(T).
Each runtime caches native addresses by System.Type after the first native-name resolution;
module initialization is ensured on a cache miss if the CLR type is not yet registered.
No attribute scan or generic static cache is used. Shutdown discards addresses; registrations
survive so the same CLR Type resolves again in a new session. Conversion without an active
owner-thread session is rejected. The mapping enables read-only inputs only; the paired
FromBoundary converter rejects unsupported native-to-managed use. Runtime type arguments use the current versioned Object ABI.
There is no expansion of arbitrary C++ template bindings.

String arguments map native ScriptText to System.String. The public mapping flag
ManagedScopedArgument makes ManagedToBoundary return a disposable scope whose Value
is the unmanaged wire argument. Generated wrappers dispose it after invocation,
including exception paths. Such mappings support inputs only. ScriptText.Pin pins
the UTF-16 string, preserving lengths and embedded nulls. Callback conversion copies
the borrowed native text into an owning managed string. Script authors use string
and never construct or retain the wire value.

String value returns map to System.String through the return-only StringResult
wire. Its UTF-16 buffer, code-unit length and release callback transfer together.
The receiving converter copies to its owning String/string and consumes the
buffer exactly once, including failed conversions. Native allocations are
released by the native callback; managed callback results use NativeMemory and
its managed release callback. Empty strings carry no allocation. This works in
ordinary native returns and managed virtual/base-call round trips; embedded
nulls and unpaired surrogates are preserved. StringResult is a consuming
return-only conversion, not a borrowable or reusable wire value. Never use it
as a parameter mapping or retain/copy it for a second conversion. General
NativeCleanup/ManagedCleanup hooks remain unsupported; StringResult's explicit
converters implement this return ownership contract. Getter and setter may
use different native mappings when both resolve to the same managed type.
