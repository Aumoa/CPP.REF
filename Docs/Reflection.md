# Reflection Metadata Bootstrap

libeEngine uses short macro markers for declarations consumed by HeaderTool:

```cpp
#include "ReflectionMacros.h"
#include "Actor.generated.h" // Last include in this header.

namespace libe
{
    LIBECLASS()
    class Actor : public Object
    {
        GENERATED_BODY()

    public:
        Actor() noexcept;
    };
}
```

`LIBECLASS` marks a class or struct for type metadata. `GENERATED_BODY` marks the generated-code insertion point. By convention, put `GENERATED_BODY` first in the class body before any access label; this is guidance, not a parser requirement. `Object` remains a hand-maintained root and is not marked. By convention, every engine-managed class derived from a managed class is marked for reflection; this is not enforced by the compiler or parser. `LIBEFUNCTION` records supported public instance methods with primitive or explicitly mapped value parameters/results for C# bindings. `LIBEFUNCTION(Property)` groups Is/Get/Set accessors into C# properties with their actual private/protected/public visibility. `LIBEPROPERTY()` records mutable instance value fields and generates native Serialize overrides; see [serialization](Serialization.md). It is independent of accessor properties; class fields do not yet expose a C# API, while LIBESTRUCT fields do. Runtime method enumeration is not implemented. See [bindings](Bindings.md#minimal-instance-method-bindings) for accepted signatures and diagnostics.

Set `GenerateReflection = true` in a module's rules to enable HeaderTool. The module must directly or transitively depend on `libe.CoreObject`; CoreObject itself bootstraps reflection. Core contains String and does not depend on the object system. For each reflected header, BuildTool generates a matching `*.generated.h` and `*.gen.cpp` under:

```text
Artifacts/Generated/Reflection/<target>/<platform>/<architecture>/<configuration>/<module-id>/
```

Include the matching generated header as the **last include** in the authored header, without a blank line before it. It selects the file-specific `GENERATED_BODY()` definitions; the line number selects the class. Moving the marker triggers regeneration. The body declares `StaticType()` and the virtual `GetType()`; their definitions are in the generated source. Both return the same immutable `const Type*` for the reflected class. `Type::GetNamespace()`, `GetName()`, and `GetFullName()` return `const String&` values with owned UTF-16 names; C++ namespace separators remain `::`, and a global namespace is an empty string. The metadata and its strings live for the program lifetime. `Object` provides its own hand-written metadata without generated files.

`Type::GetBaseType()` returns the direct base type metadata, or `nullptr` for a type without a base. The base must provide `StaticType()`; if an unreflected base inherits that method, it reports the nearest reflected ancestor instead. Base names are resolved by the C++ compiler in the derived class context.

`Type::CanCreateInstance()` reports whether the type provides a parameterless Object factory. Use it with `IsAssignableFrom()` when discovering concrete extensions from an Assembly. Generated metadata omits the factory for abstract types, inaccessible default constructors and types outside the Object hierarchy. A call to `CreateInstance()` without a factory throws.

A reflected class with a base requires that base to provide a virtual `GetType()`; the generated declaration overrides it. An unreflected derived class inherits the nearest reflected ancestor's `GetType()`; annotate that class too if its own identity is needed. There is no global Assembly registry or type lookup by name. The preceding access level is restored after the generated declarations, including when an explicit label precedes the marker.

BuildTool references HeaderTool directly and runs it for selected reflection-enabled modules before planning C++ compilation on every build. Changed or missing generated files are written again; unchanged files retain their timestamps. BuildTool exports the generated include directory through module dependencies and compiles the generated sources with their owning module, including when that module has no authored C++ sources. They use the normal dependency cache and are not added to generated Visual Studio project items. Outputs for removed reflected headers are removed. Different build partitions have separate C++ outputs.

## Reflected enums

`LIBEENUM()` marks a scoped enum at namespace or global scope. Its `Type` in
the owning `Assembly` reports `IsEnum()` and `IsValueType()`. Enum declarations
have no generated body or Object factory. A header containing only reflected
enums includes `ReflectionMacros.h` directly. The [bindings guide](Bindings.md#reflected-enums)
describes C# generation and supported initializer forms.

## Reflected value structs

Use `LIBESTRUCT()` on an ordinary non-inheriting struct with `GENERATED_BODY()`.
It generates nonvirtual StaticType/GetType and Serialize/StaticArchiveSchema,
and participates in its module Assembly with Type.IsValueType set. It has no
Object instance factory, vtable or reference-counted wrapper. Annotated value
fields are serialized in declaration order, including nested reflected structs.
The Script pair receives a C# partial struct and explicit field-copy converters;
native-only fields and native padding are excluded. See [value bindings](Bindings.md#reflected-value-structs)
for supported fields, defaults, mapping precedence and current limitations.

## Managed class declarations

HeaderTool also emits partial C# classes through BuildTool's managed generation path. Object-derived classes receive parameterless native constructor bindings, with per-module native factory tables compiled by BuildTool. The owning module's Script assembly receives the class, direct mapped base and `sealed` for a native `final` class. Manual Rules mappings override generation; Object and Core numerics remain authored C# types. Both public and private reflected headers participate. See [bindings](Bindings.md) for namespace mapping, provider references and type-only declarations. The constructor bridge uses the Core Object lifetime session; desktop Launch starts that session for a target declaring scriptEntryPoint. Supported primitive/mapped-value instance methods marked LIBEFUNCTION also receive callable wrappers. Object SharedPtr/SharedRef parameters/results now use existing-object wrappers, weak identity lookup and registered factories; other richer member signatures remain future work.

## Assemblies

`Type::GetAssembly()` returns the immutable Reflection Assembly corresponding to the BuildTool module ID, such as `libe.Engine`. It is a logical module, not necessarily a separate DLL or managed assembly.

```cpp
const libe::Assembly* assembly = actor.GetType()->GetAssembly();
const libe::String& name = assembly->GetName();

for (const libe::Type* type : assembly->GetTypes())
{
    // Inspect type->GetFullName().
}
```

`GetTypes()` returns a read-only `std::span<const Type* const>` of the module's reflected types. The Assembly, its array, and its Type objects live for the program lifetime. Do not rely on enumeration order. Unannotated C++ types are excluded.

HeaderTool generates a module-level source that references each reflected `StaticType()`. A Type holds a function pointer to its module's Assembly, so accessing a linked type pulls the module table and otherwise-unreferenced reflected types out of static archives. Function-local initialization avoids static initialization order dependencies. The CoreObject table also includes the hand-written `Object` metadata; Object itself does not need a generated header. Adding a reflected CoreObject type adds it to that same table.

The generated target exposes the linked reflection assemblies through
`libe::reflection::GetTargetAssemblies()` in `Assembly.h`. The editor and
player use this catalog for native scene component discovery and construction.
It contains the target's static assemblies. Dynamic module loading is future
work. Conditional declarations remain subject to the parser limitations below.

`Type::IsExactNativeType(object)` compares the actual C++ type against the
reflected declaration. Use it when rebuilding a saved type must preserve the
concrete class, since an unreflected subclass can report its ancestor's
`GetType()`. RTTI is used only for the in-process comparison. Scene files
identify the type by module ID and qualified native name.

HeaderTool also writes deterministic diagnostic JSON to:

```text
Artifacts/Generated/Reflection/<module-id-as-path>/TypeMetadata.json
```

The document records schema version, module ID, reflected type name, qualified name, direct base spelling (unqualified names are prefixed with the enclosing namespace), source-relative header path, and marker line, plus supported function names, marker lines, const qualification, return types and ordered parameter types/names. Paths and type ordering are stable, and unchanged output keeps its timestamp.

Run it from the engine or game project root:

```powershell
dotnet run --project Source/Tools/HeaderTool/HeaderTool.csproj --configuration Debug -- generate --project . --module libe.Engine --module-directory Source/Runtime/Engine
```

```sh
dotnet run --project Source/Tools/HeaderTool/HeaderTool.csproj --configuration Debug -- generate --project . --module libe.Engine --module-directory Source/Runtime/Engine
```

The standalone command writes C++ files under `Artifacts/Generated/Reflection/Standalone/<module-id>/`.

This bootstrap parser reads headers in configured public and private include paths and handles ordinary non-template class and struct declarations, one direct base type, named nested namespaces, export macros ending in `_API`, and exactly one top-level `GENERATED_BODY()` per `LIBECLASS()` declaration. Anonymous namespaces are rejected because they do not provide stable qualified names. It skips preprocessor directive lines but does not evaluate conditional compilation or interpret property/function options. LIBEPROPERTY field discovery and automatic native serialization are implemented. Global runtime registration, native property enumeration and general managed field bindings remain future work. All generated output remains under ignored `Artifacts/`.

Type and Assembly own their names as `String` values; returned references borrow the metadata objects. Generated metadata initializes these strings on first use. Existing `noexcept` metadata accessors terminate if allocation fails during that initialization.
