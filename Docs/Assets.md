# Asset files

Commit both files together for every disk-backed asset. For example, `Box.libeasset` contains the binary mesh and `Box.libeasset.meta` contains the UTF-8 metadata. Move or rename both files together to preserve the GUID. When duplicating an asset, assign the copy a new GUID once. Rebuilding or reimporting the payload keeps the existing metadata. Project Browser shows only the asset.

```text
version = 1
guid = 149344ad-a87f-45c9-bdf5-56beae41e9f6
type = StaticMesh
```

Metadata uses one `key = value` per line. Blank lines and whole-line `#` comments are allowed. The GUID is a lowercase, hyphenated UUID. Asset-specific options can use `settings.<name> = <value>` and are exposed as strings to asset loaders. Static meshes currently have no settings that change their loaded geometry. Each key may appear once. Metadata versioning is independent of the binary payload version.

`LoadStaticMesh` requires a valid companion file with `type = StaticMesh`. To migrate a previously saved mesh, add the metadata above with a new GUID (for example, PowerShell `[guid]::NewGuid().ToString()`). The binary can be kept byte for byte. `SaveStaticMesh` replaces the binary payload only. Author the metadata alongside it on first creation. GUID-based lookup and project-wide duplicate detection are future work.
