# Asset editing

Properties displays the current `EditorSelection`: either a weak Actor reference
or an asset GUID and its metadata. Selecting a Project file clears Actor selection
and its Scene View gizmo. Assets without a specialized editor show their identity.
Single-click a Scene file to inspect it or double-click to open it.
Double-clicking uses the same [scene commands and unsaved changes prompt](Scene.md) as File →
Open Selected Scene. During Play, Project file clicks cannot open assets.

`AssetEditorRegistry` registers document factories by metadata type. It currently
registers `MaterialAssetEditor`. An `AssetEditor` builds the existing native
`PropertiesEditor` schema and owns its Save, Revert and dirty-state contracts.
Documents remain open for the workspace lifetime, retaining unsaved changes across
Actor and asset selection changes. This is a native document extension point;
automatic C# asset-editor discovery is not implemented.

## Project double-click actions

Register one native open handler per metadata type in the workspace's
`AssetEditorRegistry`. A handler can open a dedicated editor without providing
a Properties document factory. The workspace registers Scene as follows.

```cpp
m_assetEditorRegistry.RegisterOpenHandler(kSceneAssetType,
    [this](const AssetMetadata&, const std::filesystem::path& path)
    {
        HandleSceneCommand(SceneCommand::Open, path);
    });
```

The workspace owns these handlers. Each runs synchronously on the editor
thread after selection. Copy the GUID or path if it is needed beyond the call.
An unregistered type keeps its normal selection behavior. Two presses on
the same path and GUID within 500 ms and less than five pixels apart form
a pair. Opening waits for the second release so a drag can take precedence.
Focus loss, an intervening command or a canceled click breaks the pair.

## Materials

Select a game Material in Project to edit its declared Float/Color parameters,
Roughness and Metallic. The four color channels use the same multi-field row layout
and numeric drag/text editing as other Properties fields. Escape cancels the active
field edit. Reflectance stays in [0,1]; shader parameters accept finite values,
including HDR colors. There is no separate color picker yet.

Change Shader lists indexed Shader assets. A selected Shader must already have
been compiled by the target build. Matching parameter names and component counts
keep their values; new parameters take the Shader defaults. Engine-owned Materials
outside the game's Assets tree are read-only. Their Shaders may be used by game
Materials.

The registry shares each live Material by GUID, so every component using that
Material observes the edits. Edits run on the owner thread; rendering still takes
a value snapshot before handing work to the render thread. A property edit needs
neither a native rebuild nor a Shader compilation. Scene files retain GUID
references and are not modified by editing a Material.

Save Asset or Ctrl+S (Command+S on macOS) with a Material selected writes its
document. Shift+Ctrl/Command+S remains Save Scene As. Revert Asset restores the last
loaded/saved Shader, parameters and reflectance, including the live preview.
Numeric edits, Shader changes and Revert Asset each form one entry in the shared
Edit → Undo / Redo history. Escape cancels an active edit without recording it.
Selection changes and opening another scene retain Material history. Opening another
scene discards that scene's editing history.

Dragging a Material from Project onto a mesh in Scene View records one scene
transaction. Undo and Redo restore the previous or new assignment on the mesh
component. The Material asset's own saved state is independent of the assignment.
For an exact component, drop the Material on its Material field in Properties.
Static and skeletal mesh components both support this. Click the displayed Material
to open the Project tab and reveal the asset while keeping the Actor in Properties.

The State row compares the current Shader, parameters and reflectance with the last
successful load or save. After a save, Undo can make the Material modified again.
Redo to the saved values clears the indicator. Undo, Redo and Revert update the live
preview without writing to disk. The workspace does not automatically save Materials
when selection changes or the editor exits.

`SaveMaterial` writes a temporary payload in the destination directory and renames
it over the existing asset only after the complete write succeeds. It verifies the
destination's metadata type and GUID and leaves the `.meta` file unchanged. A
failed save retains the live draft and previous document. Serialized Float values
use nine significant digits for round-trip precision. Legacy reflectionTint data
is preserved for compatibility.

## Refresh

Use File → Refresh Assets, the Project browser's Refresh button or Ctrl+R
(Command+R on macOS) in edit mode. This reindexes GUID paths and checks file
paths, sizes and write times under the project Assets directory, deployed
engine assets and compiled Shaders. A Windows editor configured with a
[native game DLL](NativeBuild.md#refresh-the-running-editor) also checks
the DLL and surface shader build in the background.

With no changes, selection and undo history stay intact. Changed assets
cause a fresh registry and scene to be prepared. A clean saved scene is
reread by GUID. A new or modified scene is reconstructed from the current
in-memory snapshot, keeping unsaved scene values. External edits to a
modified scene are not merged. Save or revert dirty Material documents
before reimporting assets. A code-only refresh can keep open Materials.

Successful scene replacement clears scene history. Replacing the registry
also clears asset history and reopens the selected asset if available.
A build error or unreadable replacement scene leaves the current scene
in use. Fix the problem and refresh again. Internal registry scans during
Save and Open only update the index and preserve live Material drafts.

The existing offscreen editor integration case covers live Material edits,
Escape, selection changes, Undo/Redo across a save point, failed-save recovery,
Revert and Shader switching.
It uses isolated game assets and does not edit the user's project files.
