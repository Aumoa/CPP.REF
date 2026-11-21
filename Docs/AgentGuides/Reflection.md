# Reflection contracts

## Reflection Generation

- Reflection annotations are the marker macros `LIBECLASS()`, `LIBEGBODY()`, `LIBEPROPERTY()`, and `LIBEFUNCTION()`; they are exceptions to the general macro naming convention.
- By convention, put `LIBEGBODY()` first in the class body before access labels. Include the matching `*.generated.h` last among the authored header's includes, with no blank line separating it from the preceding include. Object remains the hand-maintained root without a generated body.
- Modules opt in with `GenerateReflection` and must directly or transitively depend on `libe.CoreObject`; CoreObject itself is the bootstrap exception. HeaderTool generates a header and source per reflected public or private header under `Artifacts/Generated/Reflection/<Target>/<Platform>/<Architecture>/<Configuration>/<Module>/`. BuildTool runs HeaderTool before native compilation on each build, exports the include directory, and compiles generated sources with the owning module without listing them in IDE projects. Modules with generated sources produce an archive even when they have no authored source files; unchanged generated files retain their timestamps.
- `Type` is immutable metadata exposed by a stable `const Type*`; `GetType()` uses virtual dispatch and `StaticType()` returns the same per-type instance. Names use C++ `::` qualification. Unreflected subclasses report their nearest reflected ancestor.
- Reflection Assembly corresponds to one module ID, not necessarily a binary. Type and Assembly own their UTF-16 names as `String`; name getters return borrowed const references. Type exposes its immutable owning Assembly; Assembly exposes the module reflected types through a read-only span. HeaderTool generates an explicitly referenced module table so static archive linking retains otherwise-unused reflected types. The CoreObject table includes hand-written Object. Initialize lazily without a global registration side effect; do not promise enumeration order.
- The bootstrap parser does not preprocess headers; a global Assembly registry, properties, functions, serialization, and callable bindings are not implemented. BuildTool provides generated managed projects and public manual mapping manifests, without HeaderTool member wrappers. See `Docs/Reflection.md`.

## Bindings foundation and future runtime direction

- Read [Native and managed bindings plan](../Bindings.md) before implementing binding generation, manual type mappings, object control blocks or interop exceptions. It defines C# Core, public engine/user mappings, forced destruction and original-exception round trips. Managed projects and public mapping declarations are implemented; object lifetime, hosting, exceptions and automatic wrappers remain future contracts.
