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

`LoadStaticMesh` requires a valid companion file with `type: StaticMesh`. When converting old metadata to YAML, keep its GUID and move any `settings.*` keys into the `settings` mapping. If the mesh has no metadata yet, generate a GUID once (for example, PowerShell `[guid]::NewGuid().ToString()`). The binary can be kept byte for byte. `SaveStaticMesh` replaces the binary payload only. Author the metadata alongside it on first creation.

## Static mesh channels

`StaticMesh` requires positions and a nonempty, indexed triangle list. Normals, UV0 and linear RGBA Color0 are independent optional channels. A present channel has one value per position. All channels share the same vertex index.

`SaveStaticMesh` writes v2. After the `LIBE` and `MESH` magic words, the header stores the version, vertex count, index count and channel mask. Bits 0, 1 and 2 indicate normals, UV0 and Color0. The payload stores contiguous positions (three floats each), then the present normal (three floats), UV0 (two floats) and Color0 (four floats) arrays in that order, followed by 32-bit indices. All words are little-endian. The reader also accepts v1, unpacking its interleaved positions, normals and UVs with Color0 absent. Existing asset files and their GUIDs remain valid.

## GUID references

Persist the asset GUID as the reference. Use `AssetRegistry::FindPath(guid)` to resolve its location and `AssetRegistry::LoadStaticMesh(guid)` to load a mesh. Loaded assets expose the GUID through `Asset::GetGuid()`. In-memory assets may have an empty GUID.

The registry scans its configured roots on `Refresh()` and returns diagnostics for entries that could not be indexed. Duplicate GUIDs across the roots are ambiguous and loads fail until the duplicates are resolved. Open the project or click **Refresh** in Project Browser after moving asset files on disk. The editor indexes the deployed engine assets and the open game's Assets directory, and loads both built-in primitives and meshes dropped from Project Browser by GUID.

Scene assets use the same companion metadata convention and store mesh references by GUID. See [Scene files](Scene.md#scene-files). BuildTool still stages engine assets from explicitly declared build inputs. Update those inputs and clean the target if you relocate a staged engine asset in the source tree.

## Project Browser

Use the folder tree to navigate across folders and the contents pane to browse the selected folder. Each pane scrolls independently. The path above the panes shows the current folder. Use **Up** to return to the parent folder, including when a narrow dock shows only the contents pane.

The Project tab can move between dock groups or into a floating window. Its placement is saved with the project layout. A layout saved before the Project tab was introduced opens it below the Outliner on first restore.

**Filter names** matches entries in the current folder. Press Escape to clear the filter and Enter to leave the field. Select an asset in the contents pane or drag a static mesh into Scene View to place it.
