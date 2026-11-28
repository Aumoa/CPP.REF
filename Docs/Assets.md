# Asset files

Commit both files together for every disk-backed asset. For example, `Box.libeasset` contains the binary mesh and `Box.libeasset.meta` contains UTF-8 YAML metadata. Move or rename both files together to preserve the GUID. When duplicating an asset, assign the copy a new GUID once. Rebuilding or reimporting the payload keeps the existing metadata. Project Browser shows only the asset.

```yaml
version: 1
guid: 149344ad-a87f-45c9-bdf5-56beae41e9f6
type: StaticMesh
settings:
  source: "Box: authored mesh"
```

Metadata is a single YAML document with a root mapping. The GUID is a lowercase, hyphenated UUID. The optional `settings` mapping accepts scalar values and exposes them as strings to asset loaders. Static meshes currently have no settings that change their loaded geometry. Each key may appear once in its mapping. Tags, anchors and aliases are unsupported. Metadata versioning is independent of the binary payload version.

`LoadStaticMesh` requires a valid companion file with `type: StaticMesh`. When converting old metadata to YAML, keep its GUID and move any `settings.*` keys into the `settings` mapping. If the mesh has no metadata yet, generate a GUID once (for example, PowerShell `[guid]::NewGuid().ToString()`). The binary can be kept byte for byte. `SaveStaticMesh` replaces the binary payload only. Author the metadata alongside it on first creation. GUID-based lookup and project-wide duplicate detection are future work.
