# Native and Managed Bindings Plan

Status: stage 1 implemented (managed project foundation, public mapping declarations and target build integration). The opt-in native reference-lifetime foundation in stage 2 is implemented (see [Object reference lifetime](ObjectLifetime.md)); native Scene/Actor/Component and Widget-tree ownership migration is implemented; C# class identities and explicit manual type mappings are implemented. Generated parameterless Object construction, wrapper retention, deferred finalizer releases and native constructor errors are implemented through an explicitly initialized ABI session. Engine runtime hosting and general callable member bindings remain planned. Native lifetime contracts remain authoritative; the minimal constructor bridge does not initialize .NET or run scripts during engine startup. See Docs/BuildTool.md for available APIs and paths.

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

- `Object`: abstract partial inheritance root. A generated constructor forwards its native type name through protected constructors to `Object(string nativeType)`, which creates one native instance. `IsAlive`, static `Destroy(Object)` and `Dispose()` expose the implemented lifetime contract below. The protected parameterless constructor remains managed-only for hand-written CLR types. `System.Object.GetType()` retains its CLR meaning. Wrapping an existing native object and a wrapper lookup registry are not implemented.
- `Vector2f`, `Vector3f`, `Vector4f`: mutable component values, bounds-checked indexers, arithmetic, dot/cross products, norms, normalization and approximate comparison.
- `Quaternionf`: imaginary vector plus W, normalization, conjugation/inversion, axis-angle in radians and Hamilton multiplication (right rotation first).
- `Matrix2x2f`, `Matrix3x2f`, `Matrix3x3f`, `Matrix4x4f`: row-major values with named rows, checked element access, row-vector multiplication, identity and approximate comparison. Square matrices support transpose and pivoted inversion; 4x4 also supports affine TRS construction and point/direction transforms. This is an initial useful subset of native Matrix APIs, not complete API parity.
- `Transformf`: position/rotation/scale, affine matrix and forward/inverse point/vector transformations; scale, rotation, then translation. Nonuniform composition is not represented as a TRS.

Value types use sequential 4-byte packing and contain no managed references or arrays. Tests fix managed sizes and field offsets; this does not yet establish a native calling convention or authorize blindly reinterpreting a native SIMD/template type. CoreObject registers Object, the implemented numerics and String through type-only BindingMappings in its Rules. Concrete boundary converters remain future work; no nonfunctional conversion names are registered. Math executes entirely in managed code, without a native call per operation. Normalization rejects zero/non-finite norms, vector division rejects zero, and inversion rejects singular/non-finite or unrepresentable results. Exception classes are ordinary .NET arithmetic/argument exceptions; floating point results need not be bit-identical across languages/toolchains.

`new Quaternionf()`, `new Transformf()` and their `Identity()` methods produce identity values. CLR `default(T)`, zeroed arrays and uninitialized fields always contain zero bits and bypass struct constructors; a default quaternion/transform is therefore not an identity rotation/transform. Initialize these values explicitly before rotating or transforming. Vector/matrix defaults are zero, and matrix identity is explicit. Equality compares float components exactly (including IEEE NaN behavior), while `NearlyEquals` uses an absolute epsilon. Use `System.String` for managed UTF-16 text; do not introduce a redundant managed String wrapper. Native string transfer still needs explicit length/lifetime handling in the future bridge.

## Public manual type mapping

Both engine and user code must be able to declare manual mappings through a public, tracked build definition mechanism. Prefer typed Rules declarations referring to ordinary authored C++/C# conversion implementations. Stage 1 exposes BindingTypeMapping through ModuleDefinition.BindingMappings; never hide standard mappings in a generator-only table. These are validated declarations/manifests at this stage; type identity is consumed by the class generator; runtime converters remain future work.

A type-only mapping identifies NativeType, ManagedType, ProviderModule and NativeHeader, with optional tracked InputFiles. Boundary representations, conversion functions in both directions, supported parameter/return forms, ownership and temporary-resource cleanup are optional as one complete conversion declaration; partial conversion declarations are rejected. Validate duplicate registrations, unresolved providers and unsupported signatures with source diagnostics. Mapping dependencies are explicit build inputs and participate in generation invalidation.

Hand-written Object and numerics use this same mechanism. A compatible value layout may permit direct transfer, but do not assume that native SIMD alignment, padding or template representation matches a managed struct. Define and verify the boundary layout first. Strings require explicit UTF-16 length/lifetime handling and preservation of embedded nulls and unpaired surrogates.

HeaderTool eventually generates wrappers and connection code for supported reflected classes, structures, enums and members. Today LIBECLASS/LIBEGBODY type metadata, C# class generation and parameterless Object constructor bindings are available, with reserved property/function markers; LIBESTRUCT, LIBEENUM and member/signature analysis are planned extensions, not available features. Unsupported forms must be diagnosed rather than guessed. Object remains the hand-maintained reflection-root exception.

## Generated C# class identities

BuildTool evaluates reflected public and private headers through HeaderTool, then asks its C# generator to write one deterministic `ReflectedClasses.g.cs` per managed pair and configuration. Both editing-project generation and direct target builds use this path; csproj files are not required. Headers are read asynchronously with bounded module/header parallelism. A build refreshes its reflection snapshot and shares it between native metadata and both binding generators, including repeated builds after a header is renamed or removed. The parser still does not preprocess C++.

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

The compiler verifies that each manually mapped managed type exists in its declared provider or the target framework. The mapping manifest records manual identities and generated classes. Changed/deleted reflected declarations update the single generated source; unchanged generation preserves timestamps and incremental builds remain current. Generated bases contribute real assembly build dependencies.

Object-derived generated classes also receive a public parameterless constructor and, when not sealed, a protected native-type forwarding constructor. The mapping for the hand-written root declares `IsObject = true`; generated descendants inherit that category through metadata. Manually mapped Object bases use the same flag and must implement a protected `string nativeType` constructor forwarding to Object. Other mapped values and unrelated reflected classes remain declaration-only. Automatic native factories are generated only for automatically generated Object classes; manual classes need their own construction support in a later extension.

## Minimal native constructor bindings

HeaderTool writes per-module `ObjectFactories.gen.cpp` below `<Configuration>/Native/<Module>/`. Each factory includes the declaring header in its own module's compile context, including Private headers, and calls `MakeShared<T>()`. A target-entry `TargetObjectBindings.gen.cpp` explicitly references those tables and exports `LibeGetObjectBindingApi`. BuildTool compiles these generated sources alongside reflection/native code and links the tables through the ordinary static archives. No per-module DLL assumption or dynamic static registration is used. Editing generation also refreshes the inputs, but actual builds do not require IDE files. Removed factories drop out of compilation and archives.

The exported function returns a versioned, sized C-compatible function table. The host passes its address to `NativeObjectRuntime.Initialize`; this establishes a single owner-thread session. The host must serialize initialization/shutdown and keep the native code loaded until session disposal has finished. The engine does not host .NET or invoke this initializer automatically yet. CPU integration tests load one test-only native shared library to exercise the same generated tables; production module layout stays static.

After initialization, `new Actor()` creates one native Actor through the generated factory. Derived constructors forward the most-derived native type name without constructing native base objects separately. Factories use native compiler traits to reject abstract types, inaccessible constructors and classes requiring arguments with a native error; the parser does not infer C++ abstractness or constructor signatures. Arguments, fields, properties, methods, managed callbacks, reflection lookup of existing native instances and value converters are outside this increment. A constructor without an initialized session fails explicitly.

Each wrapper privately owns a SafeHandle lease containing one native SharedPtr. `Dispose()` releases that wrapper's strong reference; it does not force native destruction if another native owner remains. `Object.Destroy(value)` invalidates the native object through its existing control block, independent of remaining references. Repeated Destroy/Dispose are harmless; IsAlive reports false after invalidation, disposal or session shutdown. A session never strongly roots its CLR wrappers, and this API does not expose raw Object pointers or permit adoption into a second reference group.

The low-level ABI trusts valid output pointers and live object/error leases supplied by the binding implementation; it does not validate arbitrary or stale handles with registry lookups. SafeHandle owns each lease and releases it exactly once, including repeated Dispose calls. The registry tracks outstanding leases for session shutdown only. Null wrappers and managed-only Object subclasses have no native lease, so Destroy returns false for them.

SafeHandle release from any thread queues a preallocated intrusive node atomically; it performs no allocation, Object access or reference-count change on the finalizer thread. `NativeObjectRuntime.Collect()` drains releases on the owner thread. Owner-thread explicit disposal also collects pending releases. The host must pump Collect while a session is active. Disposal on the owner thread drains pending releases and releases all remaining wrapper/error leases before marking the session inactive; surviving wrappers cannot call stale native pointers or revive in a later session. Native owners may still retain their own references.

Every construction/query/destruction ABI stub catches native failures and returns status plus an owned error lease. A NativeException copies the UTF-8 `what()` message (or a fallback) and retains the original `std::exception_ptr` through a SafeHandle token, collected on the native owner thread or at shutdown. Allocation failure during error capture returns a token-free failure and cannot unwind across the ABI. Nested managed/native callbacks and original-exception round trips are still future work; retaining the original native exception here does not claim those paths exist.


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

Desktop startup will initialize .NET, enter a managed entrypoint, then invoke the native engine through the same checked boundary. Use hostfxr/nethost for the desktop host. The managed entrypoint itself and callbacks on other threads require boundary guards. Treat the proposed safe mode as a scoped interop exception protocol, not a memory-safety sandbox or one process-wide flag. Asynchronous failures require an explicit completion/Task protocol later and cannot be thrown into a caller that already returned.

A per-module managed assembly does not require a per-module native DLL. The current native graph uses static libraries. Choose and validate a native function-table/export resolution mechanism before real calls; do not assume that DllImport of each native module ID will work. Hosting, token handling and mapping ABI must remain independent of final product binary layout.

## Mobile boundary

Android/iOS implementation and detailed integration are outside the current work. Preserve the C++ core plus C# scripting model with authored C# compiled into the application before deployment; a Native AOT approach is acceptable where supported by the future target/toolchain. Do not promise arbitrary post-deployment C# compilation or dynamic assembly loading. Mobile-specific build, packaging, initialization and AOT registration paths are future work. hostfxr is the desktop initialization implementation, not a cross-platform requirement. Do not expand current implementation scope merely to add mobile infrastructure.

## Implementation sequence and acceptance

1. **Completed: managed project foundation and public mapping definitions**: remove GenerateBindings; derive automatic pairs; implement C# Core composition, authored/generated membership and dependency validation; expose pairs in editing solutions and integrate target-wide managed builds. Verify that tool bootstrap stays independent and regeneration is deterministic. Project generation alone does not imply a functioning runtime bridge.
2. Object lifetime foundation: **native foundation implemented** with MakeShared, ObjectReferencer, SharedPtr/WeakPtr and call borrows (see ObjectLifetime.md); Scene/Actor child registries, Panel/Widget trees and Engine-owned Scene/TextBlock have migrated, including direct Destroy notification, external strong reference access and operation pins. Widget RemoveChild is an explicit live detachment operation for reparenting; forced destruction invalidates the subtree. Verify final release, forced/double Destroy, stale/weak handles, reentrant active-call destruction, iteration/exception unwinding, thread-affine finalization and cleanup. Existing identity and lifecycle guarantees must not silently regress.
3. Minimal desktop host and manual boundary proof: **constructor bridge implemented** with explicit initialization and tested native creation/retention/release/forced Destroy/error tokens; desktop hosting remains next. Then connect C# Core, Object and one value-type mapping through a selected ABI. Verify layout/conversions, wrapper identity/release, error-token cleanup, nested/reentrant calls, both original-exception round trips and shutdown. Start with synchronous calls; expand desktop validation across Windows, Linux and macOS as this path becomes available.
4. Automatic HeaderTool bindings: class identities and parameterless Object constructor bindings with mapped inheritance are implemented; next add one supported ordinary member signature end to end, then expand properties, structures and enums incrementally with precise unsupported-input diagnostics. Validate user-declared manual mappings as well as engine mappings. Add C# inheritance/callbacks and asynchronous APIs only after their lifetime and exception protocols are specified.

Each stage is separately reviewable and committable. Regenerate editing projects when source membership or generation behavior changes. This plan does not authorize implementing all stages in one task.

## Constructor bridge validation

On 2026-11-21, Windows and WSL Linux passed Debug/Release CPU integration tests using generated classes across a public-base/private-derived module boundary. Checks cover one most-derived native construction, shared CLR identity, explicit release and forced/double Destroy, finalizer/foreign-thread queues, wrong-thread rejection, native constructor failures, abstract-constructor rejection, ABI mismatch, shutdown/restart with stale wrappers, unchanged factory timestamps and removed factories. Windows additionally passed the 78 selected build/generation/reflection/lifetime checks and HeaderTool's 11 tests; Linux passed the seven selected constructor/reflection/native-lifetime checks plus the final private-header constructor cases. Both actual EditorEngine Debug targets built, and Windows Visual Studio/Linux VS Code editing projects were regenerated. These are constructor/lifetime checks, not a proof of engine .NET hosting, callbacks, member APIs or GUI execution.
