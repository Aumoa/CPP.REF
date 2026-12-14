# Scene asset dependencies and deferred loading

Design for ENG-0007. The first milestone provides the
[deferred native Material field](Serialization.md#deferred-native-material-fields)
through editor selection, scene serialization and player packaging. Native
`SharedPtr<Material>` properties support
[resolution on scene load](Serialization.md#native-material-fields).
[Additional Assets](PlayInEditor.md) supplies target-level roots and
[RuntimeAssets](NativeBuild.md) uses Assets-relative paths.
Gameplay decides when to load a reference and how long to retain the result.
[Native data assets](Serialization.md#native-data-assets) store reflected
property records and contribute their saved references to the same dependency walk.

## Packaging before ENG-0007

- `GameContent.PrepareAsync` indexes game and engine assets using `.libeasset.meta`.
  For a standalone Engine game it stages the selected game scenes and eligible
  non-scene assets under `GameContent/Assets/{Game,Engine}`. It writes the ordered
  build scene GUIDs to `Scenes.txt`. The ordinary player directory can contain
  unused content.
- `GameContent.PackageFiles` starts from the build scene list and registered
  `RuntimeAssets` GUIDs. The scene reader knows the legacy mesh, material and
  animation clip fields. Material adds its Shader and optional ColorTexture.
  SkeletalMesh and AnimationClip add their Skeleton. Shader adds compiled bytes.
  Saved reflected game properties are cooked but do not contribute dependencies.
- `GamePackage.WriteAsync` consumes the selected file list and cooks Scenes and
  Materials for deployment. Desktop publication and the Android and iOS assembly
  paths reuse that content selection. The editor source tree and an ordinary
  player build can hide dependencies absent from the deployed package.
- `NativeBuilder` resolved `RuntimeAssets` from the module directory.
  Recognized engine assets become dependency roots. Desktop loose files keep
  their project-relative destination beside the executable.

## Deferred asset values

A native game Component field and call site:

```cpp
LIBEPROPERTY()
AssetRef<Material> m_sandMaterial;

// In the game event that first displays sand:
if (m_sandMaterial)
{
    mesh.SetMaterial(scene.LoadAsset(m_sandMaterial));
}
```

`AssetRef<T>` stores an optional GUID by value. Copying it, opening a scene and
starting Play do not resolve it. The typed Scene loader delegates to the
scene's existing AssetRegistry and returns the same owning handle as the
corresponding registry loader. Loading a nonempty reference retains the existing
type and missing-asset error behavior. An empty field represents no assignment.
Existing live material caching and ownership remain with AssetRegistry and its
callers.

The reflected property drawer uses the registry to list compatible project and
engine assets. It stores only the selected GUID, shows missing selections with
their GUID, supports clearing, and uses the existing Properties edit and undo
flow. Scene Save persists the selection. Referenced assets can move within the
indexed roots with their metadata GUID intact. Game settings saved as a data
asset use the same field type. For the first use case, a Component in the scene
can own the selection directly, which also gives designers a place to inspect it.

Representation inside a serialized property record:

```yaml
m_sandMaterial:
  "$asset":
    type: Material
    guid: 57dc1eb1-e398-416d-9df0-57e84a2df103
```

The archive emits the reserved record from the typed value. An unset reference stores an empty GUID string. Ordinary strings, including
GUID-looking strings, retain their
existing meaning. Native reflection and the archive schema identify an asset
reference and its expected type, and the cooker validates the record against
that schema. The authored form gives the pre-build dependency planner enough
information to read edges without constructing gameplay objects, invoking class
defaults or loading game assemblies. The cooked field stores the GUID with the
reference kind and expected type in the schema identity. YAML and cooked loads,
PIE cloning and Undo must preserve the value without performing an asset load.
Old scene formats and built-in component links remain readable. When adding a
field to an existing reflected type, follow the current Save and recook workflow
to materialize it in authored scenes. The same reference contract can be used
from managed serialization after its field and inspector support is added.

## Dependency planning

1. Seed the walk with the ordered game scene list and the additional typed roots
   for the selected target. During migration, supported asset declarations in
   `RuntimeAssets` also seed the walk. Keep scene launch order in `Scenes.txt`.
   Additional roots are content entries, with scene selection staying in the
   scene list.
2. Each supported asset format reports its direct dependencies and their
   origins. Scenes read typed values under actor, component and supported script
   properties, plus legacy scene links. Supported data-asset formats report
   references from their serialized properties using the same value codec.
   Material and binary skeletal formats retain their existing edge readers.
   The common walker handles GUID deduplication, cycles and deterministic
   output. Validate each incoming expected type before skipping an already
   visited GUID. Carry origin information through traversal so a missing GUID,
   wrong type or invalid reference reports the root and asset/field chain.
3. Apply existing Server and platform/configuration eligibility to both legacy
   and new edges. Keep filtered assets distinguishable from unknown GUIDs.
   Server strips Shader, Material and ColorTexture on the existing path.
   An explicit profile root incompatible with the target should diagnose its
   exclusion. Gameplay shared with headless targets must call the loader only
   on targets that use that asset. Keep the mobile Script Actor restriction.
4. Hand only the resulting package file set to the existing cooker, including
   each selected asset's metadata and required compiled Shader output. Keep
   the initial change scoped to deployed packages. Ordinary player staging
   retains its current broader behavior and shader compilation remains under
   its existing build rules.

## Additional roots and loose files

Extend the existing Build Settings window and `ProjectSettings/BuildSettings.yaml`.
The editor uses the manifest's `playerTarget` for **Additional Assets** and
adds items selected in the Project panel. Version 2 stores `additionalAssets`
as a mapping from target name to typed asset records. A version 1 settings file
opens with an empty additional list. Saving retains other targets' entries and
the existing external-edit check. For a different target, author its list under
that target's name and package it with BuildTool's `--target`. A profile entry includes the asset and its
dependencies in that target's package. It creates no runtime preloads or
implicit lookup keys. Scene-independent code can obtain the reference from an
included catalog asset or supply the GUID when it makes its runtime choice.

Give loose files a separate input path through module rules:

```csharp
RuntimeAssets = ["Harbor/Delivery.txt", "UI/Fonts/GowunDodum.OFL.txt"],
```

The owning module's project supplies the `Assets/` root, independent of module
depth. For desktop loose files, copy to `<executable-directory>/Assets/<entry>`.
Check the declared path before normalization, rejecting rooted paths and
parent traversal. Check the resolved source, including intermediate links and
the Assets directory itself, against the owning project boundary. Fail if the
path crosses into another project, including a nested project root. Check the
normalized destination for collisions. Preserve the current platform packaging
rules for loose files, including mobile restrictions.

Change the engine's existing rules in the implementation commit and document
the same prefix removal for external games. The runtime path diagnostic directs authors of old `../../Assets/…` declarations
to remove the path prefix through `Assets/`. Coordinate the engine adoption
with the game rule update. Engine asset entries already declared in
`RuntimeAssets` can adopt the new path syntax first, then move to a reflected
field or a build target's Additional Assets list when gameplay is wired.

## Implementation and acceptance

1. Introduce the typed value and reusable direct-reference reader. Ship the
   native Material field through scene Save, editor selection, the cooker and
   deferred runtime load. Use the DataAsset format for native record values and follow its stored typed
   references using the same dependency reader.
2. Add target-specific Additional Assets in Build Settings. Migrate the owned
   module declarations and verify the loose-file resolver at multiple depths
   in both engine and game projects.
3. Extend `GameContentTests` with a selected scene containing a reflected field,
   indirect Shader/Texture dependencies, a shared edge, a circular reference,
   a target-specific extra root, and unused content. Cover wrong-type and missing
   references with origin paths, server stripping, and rooted, traversal and
   escaping-link paths.
4. In an engine fixture, change the assignment in the offscreen editor and save
   it, then build with the official `BuildTool package --output <clean-dir>`
   path. Move the resulting package to an isolated path and run a headless
   probe without access to fixture sources or ordinary build outputs. Assert
   that the asset can be loaded on the game event, selected files are present
   once, unused assets are absent, and both loose files retain their paths.
   Check the alternate target's package for the expected difference.
   Harbor can then adopt the same field for its cargo sand Material.

Related contracts: [Serialization](Serialization.md),
[asset editing](AssetEditing.md), [standalone packages](NativeBuild.md#standalone-game-packages).
