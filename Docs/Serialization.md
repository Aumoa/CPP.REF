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
`LIBEFUNCTION(Property)`. The latter still generates C# properties from methods;
LIBEPROPERTY does not yet expose fields to C# or runtime property enumeration.

For a reflected class with fields, GENERATED_BODY declares a public virtual
Serialize override and the matching `.gen.cpp` defines it. Do not declare a
second Serialize in that class. Generation calls the base once, then visits
fields in declaration order within a record named by the qualified class name:

```cpp
void Player::Serialize(Archive& archive)
{
    Actor::Serialize(archive);
    archive.Record("game::Player", [&]
    {
        archive.Field("m_health", m_health);
        archive.Field("m_displayName", m_displayName);
    });
}
```

Class records separate same-named fields in different inheritance levels.
Classes without annotated fields inherit their base serializer and may override
it manually. Hand-maintained serializers should use named Field/Record calls
if they must support YAML. Saving must not change logical object state.

The bounded parser supports one ordinary value declaration per annotation,
including qualified/template type spellings and ordinary initializers. Static,
const, volatile, pointer/reference, C array and bit-field declarations are
rejected with source diagnostics. Only empty LIBEPROPERTY() options are accepted.
Automatic overrides currently require an Object-derived class; reflected value
struct serialization is not generated. Unsupported value codecs produce C++
compile diagnostics rather than guessing raw layout.

Field dispatch supports primitives, String and enums, an ADL
`SerializeArchive(archive, value)` customization, or a member Serialize. Include
`NumericsArchive.h` to serialize generic Vector, Matrix, Quaternion, Transform and
Color values. Its dependent templates keep Numerics independent of Core. Camera
has an equivalent value customization. Ownership handles, raw addresses and CLR
fields have no implicit wire representation.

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

BinaryWriter/Reader use the versioned `LRA1` named-payload protocol. Each record
and field carries a stable FNV-1a 64-bit UTF-8 name identity. Scalars carry kind
and width; strings have their own marker. Values use little-endian order,
IEEE-754 float/double bits, bool 0/1, and explicit UTF-16 code-unit lengths.
Name/order/kind/width mismatches and truncation throw. A collision-free schema
registry or automatic field migration is not provided; changing a binary schema
requires rebuilding/cooking its data, or an explicit version migration.

The earlier MemoryWriter/MemoryReader remain raw sequential value archives for
custom protocols and existing callers. Their Field/Record names add no bytes;
they must not be confused with the checked BinaryWriter protocol. Fixed-width
integrals are recommended for persistent schemas; long/size_t are platform sized.

## Scene assets and packages

The editor writes YAML scene version 2. Actor state and Component Tick, Camera
optics and Directional Light state use generated field payloads. Type/script
construction, ordered component ownership and StaticMesh/Material GUID links
remain scene-envelope responsibilities. The version 1 reader remains available;
opening an old scene does not rewrite it until Save. Native derived Actor and
arbitrary component construction remain limited to the existing scene codecs;
a generated payload alone does not register a graph factory. C# subclass
identity is preserved, but C# authored fields are not captured.

BuildTool package converts Scene and Material YAML documents to `LBA1` binary
asset documents in the package staging directory. Sources and ordinary build
staging remain YAML. Meshes already have their own binary format; compiled
Shader assets retain theirs; `.meta` files remain authored metadata. Conversion
failure preserves the previous installed package through the existing staging
transaction.

LBA1 is the graph/document envelope, distinct from LRA1 object payload streams.
It stores the same named scalar/mapping/sequence tree without YAML syntax.
Records use a byte kind (0 scalar, 1 mapping, 2 sequence), a little-endian uint32
byte/child count and UTF-8 scalar bytes. Scalars retain their textual values;
this avoids runtime YAML parsing but is not yet a typed, densely packed cooked
object graph. The native asset reader detects the header, reconstructs the
bounded document and uses the same field and graph loaders as YAML. Limits are
32 MiB and depth 12; truncated records, invalid counts and trailing bytes fail.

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

C# Serialize overrides and automatic reflected-field bindings remain deferred
until a scoped Archive binding and managed field contract are defined.
