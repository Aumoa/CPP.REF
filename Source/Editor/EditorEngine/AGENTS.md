# EditorEngine

- Use focused `OffscreenEditorTests` coverage for changes to workspace layout, splitter drags, viewport navigation, Scene and Game View, Properties or Outliner. The harness drives the editor and reads back render targets on all three desktop backends. Treat validation errors from stdout or stderr as failures. WSL with llvmpipe validates the software Vulkan path. See the [windowless regression workflow](../../../Docs/Graphics.md#windowless-editor-regression).
- Use representative PropertyDrawer cases to cover registration, selection, edit and cancel. Add a dedicated case for a new drawer only when it introduces a distinct failure worth catching.
- Follow the [automated test selection policy](../../../AGENTS.md#automated-test-selection) for native window tests. Keep production editor entry points free of test hooks.
- Keep Actor and asset selection in EditorSelection. Properties uses persistent asset documents so switching selection does not discard unsaved values; Scene View gizmos act only on Actor selection.
- Keep EditorWindow a LeafWidget. Register composed Slate content with the tab group so its EditorWindowHost owns the subtree. Move the host when docking or floating a tab, preserving the window's identity and logical open state. Preserve stable tab IDs and saved layouts.
- Follow the [asset editing contract](../../../Docs/AssetEditing.md) for Material preview, Save/Revert, registry sharing and read-only engine assets. Save failures must retain the draft and source document.
