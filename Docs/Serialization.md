# Object serialization

`Object::Serialize(Archive&)` is the native virtual payload hook. A derived class
calls its base and lists its persistent fields once, for loading and saving:

```cpp
void Player::Serialize(Archive& archive)
{
    Actor::Serialize(archive);
    archive << m_health << m_displayName;
}
```

Use a retained object and a caller-owned archive. The free `operator<<` also
dispatches through Object's virtual Serialize:

```cpp
const ArchiveOptions options
{
    .Version = 1,
};
MemoryWriter writer(options);
source->Serialize(writer);

MemoryReader reader(writer.GetData(), options);
reader << *destination;
```

Both instances must already have the appropriate concrete type; create Objects
with MakeShared. Saving uses the same non-const Serialize function as loading;
implementations must not modify logical state when IsSaving() is true. Call the
base once before derived fields and preserve field order for each schema version.

## Responsibilities and payloads

Archive and memory backends live in Core, independent of Object, reflection and
the managed runtime. CoreObject supplies Object's virtual dispatch.

| Class | Declared payload |
| --- | --- |
| Object | Empty; lifetime and type identity are runtime state |
| Actor | Name, active flag, TickEnabled, Position XYZ, Rotation XYZW, Scale XYZ |
| Component | TickEnabled |

Actor does not traverse its component list or record Scene/owner relationships.
Derived components must add their own payload: inherited Component serialization
alone does not capture Camera optics. Fields are explicit, not discovered by
reflection. The enclosing format owns concrete-type construction, file headers,
record boundaries, object IDs, asset GUIDs, reference resolution and attachment.
SharedPtr/SharedRef/WeakPtr, raw pointers, ObjectReferencer and CLR peers have no
implicit archive representation. Payload loading preserves ManagedTypeInfo; a
format can record its stable type name in the construction envelope.

The existing YAML scene format and graph/component codecs remain the current
scene persistence path. This foundation does not replace that format or capture
additional C# fields. Archive is a native RAII interface, not a generated C#
binding; C# Serialize overrides require a separate scoped-archive contract.

## Binary values and versions

- Integral values of 1, 2, 4 or 8 bytes use little-endian order. Use fixed-width
  integer types in persistent schemas: native long, size_t and enum underlying
  widths can differ between platforms.
- bool occupies one byte, exactly 0 or 1; invalid encodings throw.
- float/double use IEEE-754 32/64-bit representations, preserving signed zero
  and NaN payload bits. Enums use their underlying integer type; their semantic
  validation belongs to the class/format.
- String uses a uint64 code-unit count followed by UTF-16LE without a terminator.
  Embedded nulls and unpaired surrogates are preserved. Loading commits String
  only after reading the complete field; Core privately adopts the owned buffer
  to avoid another complete string copy.
- SerializeBytes transfers an explicitly defined byte range. It must not be
  used to persist object layout, padding or pointers. Backends synchronously
  consume/fill a complete range or throw.

ReadBytes/WriteBytes expose raw directional I/O as well. WriteBytes accepts a
const byte span, so an enclosing writer can append another writer's payload
without casting away constness. Unsupported backend directions throw.

ArchiveOptions.Version comes from the enclosing format and is available through
GetVersion() for schema branches. Memory archives contain payload only: no
implicit version or class header. Decode with the correct version or an explicit
migration path. MaxStringCodeUnits defaults to 16 Mi code units (32 MiB), applies
to reading/writing and is configurable. MemoryReader rejects lengths beyond its
remaining bytes before allocation. Unknown-length backends still enforce the
configured string limit; this is not a whole-graph allocation policy.

## Lifetime, errors and validation

MemoryWriter owns its bytes. GetData borrows storage invalidated by the next write
or writer destruction. MemoryReader borrows immutable input: keep it alive and
unchanged throughout reading. Bytes sent to a writer must not alias its output.
Archives are noncopyable; callers serialize access to an instance.

Truncation, invalid bool values and excessive string lengths throw standard
exceptions in every configuration. MemoryReader advances only after successful
raw reads. Whole-object loading is not transactional: earlier fields and the
cursor may have advanced when a later field fails. Load into a detached candidate
object/graph and commit ownership after decoding and validation. Discard a failed
archive unless its format defines recovery. Retain the Object through the call;
serialization adds no ownership mechanism.

Both SharedPtr/SharedRef arrow calls and the Object archive insertion operator
pin physical lifetime through dispatch using the existing borrow mechanism.
Explicit Destroy still invalidates handles immediately; destruction waits for
the active serialization frame to return.

The existing String, Actor and Component CPU probes cover values, malformed
input, virtual/base chaining and preserved lifetime/attachment identity. No new
runtime fixture or real-window test is needed for this contract.
