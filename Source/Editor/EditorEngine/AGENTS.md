# EditorEngine

- Use focused `OffscreenEditorTests` coverage for changes to workspace layout, splitter drags, viewport navigation, Scene and Game View, Properties or Outliner. The harness drives the editor and reads back render targets on all three desktop backends. Treat validation errors from stdout or stderr as failures. WSL with llvmpipe validates the software Vulkan path. See the [windowless regression workflow](../../../Docs/Graphics.md#windowless-editor-regression).
- Use representative PropertyDrawer cases to cover registration, selection, edit and cancel. Add a dedicated case for a new drawer only when it introduces a distinct failure worth catching.
- Follow the [automated test selection policy](../../../AGENTS.md#automated-test-selection) for native window tests. Keep production editor entry points free of test hooks.
