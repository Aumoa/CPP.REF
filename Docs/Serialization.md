# Object serialization

`Object::Serialize(Archive&)` is the native virtual payload hook. `Archive` stays
non-template so calls through Object dispatch normally. The concrete archive is
`BasicArchive<Serializer>`, which owns a compile-time selected serializer policy.
Neither Archive nor its binary backends depend on reflection, Object or the CLR.

## Reflected fields

Mark mutable instance value fields with `LIBEPROPERTY()`:

```cpp
LIBECLASS()
class Player : public Actor
{
    GENERATED_BODY()

private:
    LIBEPROPERTY()
    int32_t m_health = 100;

    LIBEPROPERTY()
    String m_displayName;
};
```

HeaderTool records name, native type, access and source line independently of
`LIBEFUNCTION(Property)` generates C# properties from methods. `LIBEPROPERTY()`
exposes value-struct fields to C#. Editor targets also get generated field
traversal for native component inspection. Serialization uses its own ordinal
path, and C# accessors for native class fields remain separate work.

A `LIBEENUM` field uses its underlying integer in YAML and cooked binary data.
The cooker reads the width and signedness from HeaderTool metadata. Preserve
explicit enumerator numbers when renaming or reordering published asset values.

For a reflected class with fields, GENERATED_BODY declares a public virtual
Serialize override and the matching `.gen.cpp` defines it. Do not declare a
second Serialize in that class. Generation calls the base once, then visits
fields in declaration order. Each generated class also provides
`StaticArchiveSchema()`. Its immutable layout includes base records first,
then the declaring class's record. The Serialize body uses numeric slots:

```cpp
void Player::Serialize(Archive& archive)
{
    archive.Schema(StaticArchiveSchema(), [&]
    {
        Actor::Serialize(archive);
        archive.Record(Actor::StaticArchiveSchema().GetFields().size(), [&]
        {
            archive.Field(0, m_health);
            archive.Field(1, m_displayName);
        });
    });
}
```

Field names remain in the static descriptor for YAML. Binary traversal uses
only numeric ordinals and the expected value kind/width; it does not hash,
compare, sort or write field-name strings per field. Descriptor identities are
computed once during lazy static initialization, independent of object values.

The schema fingerprint covers the qualified type name, base records, ordered
field names, and recursive wire kinds/widths and value layouts. Do not build
schemas from unordered registries, runtime values or process-dependent type
names. HeaderTool uses authored declaration order; source/module discovery and
YAML mapping order do not determine binary slots. Base-prefix slots and generic
Numerics dimensions are fixed by the descriptor, not object contents.

Traversal checks are retained in every configuration: out-of-order, duplicate
or omitted slots and incompatible primitive accesses throw. In particular,
conditional field traversal cannot silently write a different binary layout.
Use a separate declared schema/version for a genuinely different layout. The
fingerprint is a compatibility check, not a cryptographic authenticity check.

Classes without annotated fields inherit their base serializer/schema. A manual
serializer can provide a static schema using ArchiveSchemaBuilder, include its
base layout and add fixed fields; call Schema once around the complete body.
Do not declare a second Serialize in an automatically generated class.

The bounded parser supports one mutable ordinary value declaration per
LIBEPROPERTY(), including qualified/template type spellings. Static, const,
volatile, pointer/reference, C array and bit-field declarations are rejected.
To rename a field, declare its previous identifier in the same record.

```cpp
LIBEPROPERTY(FormerlySerializedAs = "m_speed")
float m_moveSpeed = 10.0f;
```

HeaderTool accepts one former name per field. Names and aliases in a record
must be unique. YAML loading (including edit and Play reconstruction) and
cooking accept either key. Supplying both is ambiguous and fails. Saving
writes only the current name. Keep the alias until all old documents have
been resaved. Values must be readable as the new type, including its range
and shape. Unreadable values abort loading. There is no custom type conversion.
The alias itself does not affect the binary fingerprint. A rename changes
the current key and requires recooking existing binary assets.

Object-derived classes generate
virtual serializers; LIBESTRUCT values generate nonvirtual serializers.

Custom values can provide ADL DescribeArchive(builder, std::type_identity<T>)
and SerializeArchive(archive, value), or a static schema plus member Serialize.
DescribeArchive depends only on the type and must list the exact stable slot
layout. NumericsArchive.h supplies both for generic Vector, Matrix, Quaternion,
Transform and Color without coupling the underlying math types to Core. Camera
uses LIBESTRUCT and generated serialization. Value structs declare their ordered
fields directly in their schema, without an Object base or class-owned record.
Nested LIBEPROPERTY fields use that schema automatically. Unmarked fields are
neither serialized nor reset by native loading. The native archive remains
extensible through these contracts. The C# cooker resolves reflected classes
and structs, fixed-width primitives, String and these built-in numeric shapes; unsupported
custom cooking codecs fail explicitly rather than guessing their layout.

## Choosing a format

```cpp
YamlWriter yaml;
source->Serialize(yaml);
const auto text = yaml.GetSerializer().GetText();

YamlReader yamlInput(text);
destination->Serialize(yamlInput);

BinaryWriter binary;
source->Serialize(binary);
BinaryReader binaryInput(binary.GetSerializer().GetData());
destination->Serialize(binaryInput);
```

Construct Objects with MakeShared before loading. YAML support lives in Assets,
which owns the libyaml dependency; binary support lives in Core. There is no
YAML dependency added to Core. BasicArchive accepts optional options through
`BinaryReader(options, std::in_place, bytes)` or
`YamlReader(options, std::in_place, text)`. GetVersion uses the caller's version;
it is not an automatically persisted class schema version.

YAML stores named mappings. Unknown fields are skipped, absent fields retain the
destination's existing/default value, reordered fields are accepted, and a
requested duplicate key or incompatible value throws. Loading does not reset an
already-populated object before applying present fields. UTF-16 String values
use readable UTF-8 scalars; embedded nulls are escaped. Unpaired surrogates use a
`{$utf16: "..."}` code-unit hex mapping so no units are lost. String length limits
apply to both directions. YAML positions count scalar operations, not file bytes.
Archives and their serializer state are noncopyable.

BinaryWriter/Reader use the versioned `LRA2` positional protocol: four magic
bytes, one uint64 schema fingerprint per outer object payload, then values in
schema order. Base serializers and nested value records add no headers. There
are no per-field identities, names or kind/width tags. A mismatched fingerprint
throws before invoking the restore callback. LRA1 streams require recooking.

Integers are little-endian; float/double preserve IEEE-754 bits, bool is 0/1,
and String stores a uint64 code-unit count plus UTF-16LE units. No native object
layout, padding or pointers are copied. Binary archives require a declared
schema and ordinal fields; the old Field(string_view, value) convenience is
retained only for YAML and raw memory callers. Manual Serialize functions must
use the declared-schema/slot API to participate in binary persistence.

The earlier MemoryWriter/MemoryReader remain raw sequential value archives for
custom protocols and existing callers. Their Field/Record names add no bytes;
they must not be confused with the checked BinaryWriter protocol. Fixed-width
integrals are recommended for persistent schemas; long/size_t are platform sized.

## Scene assets and packages

The editor writes YAML scene versions 2 through 6. Actor state and Component Tick, Camera
optics and Directional Light state use generated field payloads. Type/script
construction, ordered component ownership and mesh/material/clip GUID links
remain scene-envelope responsibilities. The version 1 reader remains available;
opening an old scene does not rewrite it until Save. Version 3 is used
when a scene has [Script Actor properties](#script-actor-properties). Version 4
supports both Script Actor properties and hierarchy. A child carries `parent`,
the zero-based index of its parent in the `actors` list. The loader resolves links
after creating all actors and rejects cycles and out-of-range indices.

Version 5 adds reflected native value Components. Each such record has a
qualified native type name in `type`, its module ID in `module`, and generated
named values in `properties`. Use a reflected Component with an accessible
parameterless constructor and mark authored value fields with LIBEPROPERTY.
The target's generated reflection catalog supplies its factory. A reloadable
Windows editor checks the selected DLL for its module's Components during
scene load, Refresh and Play. Named properties allow reordering and keep
defaults for missing fields. The package
cooker must find the same type and module in the player target, and the C++
reader checks that the type is constructible. Scene saves and PIE reject
unreflected derived instances instead of restoring them as their base class.
PIE and Undo restore new instances and preserve component attachment order.
Managed Component payloads remain outside this format. Mesh Components use
the existing asset reference codecs.

Version 6 adds constructible reflected native Actors. Their records contain
`module`, `type` and the named values of the Actor and its reflected bases in
`properties`. The editor restores these values into the selected game DLL's
Actor before Play. The player resolves the same identity in its linked
reflection catalog. Use a scene migration when changing the module ID or
qualified name of a saved type.

BuildTool package cooks Scene and Material into typed positional formats in
its package staging directory. Sources and ordinary build staging remain YAML;
mesh and compiled Shader formats are unchanged. `.meta` files retain their
metadata representation. Failure preserves the previous installed package.

- `LSC2` checks the fixed scene-envelope fingerprint, then reads ordered actor
  and component sequences. Each actor/component value payload is an LRA2 blob
  produced from HeaderTool's reflected field catalogue. Native code restores
  it through Object.Serialize/BinaryReader directly. Component type tags are
  explicit protocol values, independent of discovery/registration order. Asset
  GUID resolution and script construction remain envelope responsibilities.
- `LSC3` appends an optional length-prefixed LRA2 Script Actor payload after
  each actor's components. Zero length retains the constructed Actor's defaults.
  The managed codec checks the CLR schema fingerprint before reading fields.
  Scenes without managed fields or skeletal components still cook to LSC2.
- `LSC4` is used when a scene contains a SkeletalMesh component. Its explicit
  tag 5 writes a clip reference after the mesh and material references. Each
  Actor ends with the optional LRA2 Script Actor payload, as in LSC3. Skeleton,
  skeletal mesh and animation clip payloads are already binary and are copied
  with their metadata.
- `LSC5` adds an unsigned 32-bit parent index before each `LSC4` actor record.
  `UINT32_MAX` represents a root actor. This envelope is used for version 4 YAML.
- `LSC6` is used for version 5 YAML. It keeps the `LSC5` actor envelope. A
  Component tagged 255 stores its module ID and qualified type name as UTF-16LE
  archive strings, followed by its length-prefixed LRA2 values. Existing
  Component tags keep their previous layout.
- `LSC7` is used for version 6 YAML. It adds the native module ID and
  qualified type name after the Script Actor identity. Both strings are empty
  for built-in Actors and Script Actors. The native type supplies the LRA2
  schema for the Actor values.
- `LMT4` checks the Material envelope and the compiled Shader's ordered
  parameter-layout fingerprint. The cooker reads the compiled Shader metadata,
  resolves defaults and overrides, and writes the declared number of numeric
  rows. Runtime loading checks the row count and reads the values directly.
  `LMT2` and `LMT3` contain two rows and remain readable with a matching Shader
  schema.

Neither format reconstructs a named document tree. Lengths, truncated blobs,
unknown component tags, invalid values, fingerprints and trailing bytes are
validated. Legacy YAML/LBA1 assets remain readable through the older document
path, but new packages do not emit LBA1. YAML field reordering cooks to identical
bytes. Missing source fields cannot be initialized by running C++ constructors
inside the C# cooker: packaging asks for an editor Save to materialize missing
values instead of silently choosing defaults. Platform-sized primitive aliases
are rejected by the cooker; use fixed-width types for persistent fields.

### Script Actor properties

```csharp
using libe;

public struct DriveSettings
{
    [Property]
    public float Gain;
}

public sealed class Vehicle : Actor
{
    [Property]
    private bool Enabled { get; set; } = true;

    [Property]
    private DriveSettings Settings { get; set; } = new()
    {
        Gain = 1.25f,
    };
}
```

Mark mutable instance fields and read/write properties on authored C# Actors
and on the structs they contain. This includes private and inherited members.
The scene factory constructs public Actor subclasses through a parameterless
constructor.
Supported values are booleans, fixed-width integers, floats, doubles, non-null
strings, integer-backed enums, and nested non-generic structs with marked
members. Values are serialized field by field. Unmarked members retain their
current values. Defaults for a missing YAML field come from the newly
constructed instance, including for absent members of a nested struct.
Collections, reference objects, nullable values and C# Component persistence
require separate contracts.

Roslyn embeds one schema per concrete Script Actor in its assembly metadata.
Members are ordered base first, then by ordinal member name within each type.
Private accessors run on the owner thread. Keep getters free of side effects.
Restore runs after that Actor's native state and components have been restored
and before BeginPlay. Avoid using setters to look up Actors elsewhere in the
scene while it is being restored. PIE copies the same Script Actor state to its
new instance.

YAML stores named values under `scriptProperties`. The cooker reads schemas
from the player assemblies without loading or running them and uses the
native archive's positional LRA2 rules. Save after schema changes to
materialize new defaults before cooking, then recook old packages. Use the
same property layout in editor and player targets when sharing a scene.

### Native Material fields

A reflected native Actor or Component can restore a Material when the scene opens:

```cpp
#include "Material.h"

LIBEPROPERTY()
libe::SharedPtr<libe::Material> m_material = nullptr;
```

Properties selects the asset and the scene stores its GUID. Loading the scene
resolves the Material through the scene loader's asset registry, including when
reading a cooked package. Choose **None** to save an empty reference. Assign
registered assets to persisted fields since a transient Material without a GUID
cannot be saved. A missing Material fails scene loading with the registry's
diagnostic. Dedicated server packages strip render materials and their scene
fields restore as empty. Other SharedPtr fields retain their ordinary native
semantics.

### Native data assets

Use a `LIBESTRUCT(NativeOnly)` with `LIBEPROPERTY()` fields for project data. A
`.libeasset` with metadata type `DataAsset` stores the reflected schema name
and the same named property values used by YAML archives.

```cpp
LIBESTRUCT(NativeOnly)
struct SurfaceSettings
{
    GENERATED_BODY()

public:
    LIBEPROPERTY()
    libe::AssetRef<libe::Material> Surface;
};

// A field on a native Actor or Component.
LIBEPROPERTY()
libe::AssetRef<libe::DataAsset> m_settings;

// Once the configuration is needed.
const auto settings = scene.LoadAsset(m_settings).Read<SurfaceSettings>();
if (settings.Surface)
{
    mesh.SetMaterial(scene.LoadAsset(settings.Surface));
}
```

Assign the data asset in the scene's Properties panel. A project can author
the file as YAML or produce the document text with
`DataAsset::From(settings).ToYaml()`. Pair the document with the usual version 1
`.libeasset.meta` file containing its stable GUID and `type: DataAsset`.

```yaml
version: 1
schema: SurfaceSettings
properties:
  Surface:
    $asset:
      type: Material
      guid: 285194fa-79c2-4ab3-a9c8-d73ed403b4fe
```

Use the fully qualified reflected name for a namespaced struct. Opening a
scene restores its `AssetRef<DataAsset>` by GUID. `LoadAsset` reads the
document and `Read<T>()` checks the schema and restores the values into a
new `T`. A reference field in that record remains deferred. For a record
with eager `SharedPtr<Material>` fields, pass the scene registry to
`Read<T>(assets.get())`, keeping the result of `scene.GetAssets()` alive
for the call.

BuildTool follows the stored typed references in data asset properties
from scene and Additional Assets roots. It includes shared and cyclic
dependencies once and validates each reference's expected type. Data
asset payloads retain their YAML in the deployment package.

### Deferred native Material fields

A reflected native Actor or Component can declare a Material reference:

```cpp
#include "AssetRef.h"

// In the Actor or Component declaration:
LIBEPROPERTY()
libe::AssetRef<libe::Material> m_material;
```

Select the value using **Choose Material** in Properties and save the scene.
Choose **None** to clear it. The value stores a GUID and does not load a resource
when a scene opens or when it is copied for Play. At the point that needs the
Material, check the assignment and call `scene.LoadAsset(m_material)`. Retain the
returned handle wherever the Material is used. The registry applies its normal
missing-asset, type and ownership rules.

The native archive writes a reserved `$asset` record with `type` and `guid`.
An unset reference saves an empty GUID string. Packaging follows these records
under saved native actor and component properties and follows each selected
Material's Shader and optional ColorTexture. Both pointer and deferred reference fields use the same authored record for
dependency collection. Their cooked schema identities distinguish when the
reference is resolved. Save existing scenes after adding the field
to a reflected type before cooking them with the updated game binary.

## Lifetime and errors

Object's base payload is empty: referencers, native/CLR type identity and owner
back-links are runtime state. Generated fields do not traverse object graphs.
Use explicit GUID/object-ID resolution in the enclosing format.

SharedPtr/SharedRef arrow calls and the free Object archive insertion operator
pin physical lifetime through dispatch. Destroy invalidates handles immediately;
physical destruction waits for active serialization to return. Borrowed raw
Object views still require caller-managed lifetime. Scene save uses its existing
registry operation pins and the nonmutating save contract to bridge const visits
to the shared non-const Serialize hook.

A failed load is not whole-object transactional: previous fields or the input
cursor may have advanced. Load a detached candidate graph and install it only
after decoding and validation, as LoadScene already does. MemoryReader borrows
its input; keep it unchanged and alive. BinaryWriter's data view is invalidated
by another write or destruction. Raw write inputs must not alias writer storage.
The default string bound is 16 Mi UTF-16 code units; ArchiveOptions can lower it.

C# Serialize overrides and automatic class-field bindings remain deferred.
Reflected value-struct fields are copied through generated value bindings; this
does not expose a live Archive to C#.
