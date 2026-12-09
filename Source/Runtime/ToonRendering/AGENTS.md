# ToonRendering

- Own reusable cel lighting, face-shadow sampling, toon G-buffer encoding, and outline calculation here. Keep render-target and pipeline ownership, pass ordering, and actor-to-render-instance collection in RenderCore and Engine.
- Declare shared Toon Shader descriptors in this module's runtime assets. Preserve their GUIDs for existing Materials. See the [surface shader contract](../../../Docs/Graphics.md#user-surface-shaders-and-materials).
- Treat the toon G-buffer encoding, outline draw flags, and face ray group as contracts shared with the renderer. Validate changes to those contracts with a focused offscreen toon capture.
