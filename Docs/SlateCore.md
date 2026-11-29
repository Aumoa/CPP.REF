# SlateCore widget foundation

SlateCore is a native UI module independent of Engine. Widget derives from Object and is polymorphic, noncopyable and nonmovable. Widget, Panel and general widgets use the existing reflection markers and generated metadata, enabling type/base-type/assembly queries. Panel strongly owns ordered children created with MakeShared, using SharedPtr<Widget>. AddChild takes and returns SharedRef<Widget> for a detached live widget; it accepts the caller's shared handle without consuming it. RemoveChild detaches and returns a live SharedPtr, or an empty reference when the widget is not a direct child. This is a reparenting operation, distinct from forced destruction. AddChild rejects invalid widgets, already parented widgets and ancestors, and failure preserves the caller's reference.

GetChild and GetParent return borrowed views. Retain an existing live widget with AsRef; use AsPtr for nullable storage. The duplicate GetChildReference API has been removed. External WeakPtr values can observe expiration without retaining a widget. ClearChildren, Panel destruction and direct Object.Destroy invalidate child references regardless of strong counts. Destroying an attached widget immediately removes it from its Panel, including when the Panel holds its only strong reference. Parent pointers are cleared before releasing ownership, so an existing child Borrow may safely finish after its parent is physically gone. Destroying a nested Panel invalidates its subtree; merely detaching it preserves the live subtree.

Widget seals Object.OnDestroy to detach from its parent, then invokes the infrastructure DestroyChildren hook. Panel seals this hook to invalidate descendants; these are not user lifecycle callbacks. ClearChildren empties the live child list and detaches all entries before running destructors. Cleanup rejects AddChild, makes reentrant RemoveChild/ClearChildren harmless, and pins a MakeShared-owned Panel through the operation even if a child destructor releases or destroys it. Native destructors remain cleanup only, not gameplay mutation hooks. Child identity removal uses a cached pointer solely inside its owning entry, including during invalidation when SharedPtr.Get already returns nullptr; it is cleared with the entry and never used as proof of liveness.

Widget trees and borrowed pointers are confined to the owning UI thread. MakeShared returns SharedRef for new Object-derived instances, with SharedPtr used where ownership may be empty, including ColorBlock, ImageWidget, GlyphWidget and TextBlock. Legacy stack-root tests remain valid, but callers must keep such roots alive; no raw/stack adoption is supported. Engine owns its root Scene through SharedPtr and explicitly invalidates it on shutdown, failed initialization and destruction. Engine.GetScene exposes a retained reference, with a const pointee from const Engine; it returns empty after shutdown and initialization recreates a missing/invalid Scene.

## Layout

The host calls `Measure()` at the root to collect intrinsic sizes bottom-up, then `Arrange(bounds)` to assign rectangles top-down. Rectangles use root coordinates with finite, nonnegative extents. Repeat measurement after tree or content changes. Reuse the measured values when only the allocated bounds change. Keep the tree unchanged during either pass. Panels assign geometry through their layout policy, and leaves such as TextBlock report their existing content sizes.

- `HorizontalBox` and `VerticalBox` share `BoxPanel`. Content slots reserve their desired main-axis sizes. Stretch slots divide the remaining space by positive weights. If space runs out, spacing is capped to fit and content sizes shrink proportionally. All slots fill the cross axis.
- `Overlay` measures the largest width and height requested by its children and assigns them the same rectangle in insertion order.
- `Splitter` accepts up to two children. A lone child fills its bounds. For two children, it reserves an eight-pixel handle and divides the remaining space by ratio, constrained by the pane minima. When the minima cannot both fit, the panes share the available space in proportion to their minima. On a successful `BeginDrag`, the host captures the pointer and forwards movement, release and capture loss. Cancel restores the starting ratio. A change to the splitter's own bounds ends the drag and retains the last ratio.

C# modules that reference `libe.Slate` and `libe.SlateCore` can construct the concrete panels, attach and detach children, set box spacing and stretch weights, and configure splitter orientation, ratio and minima. The native host runs layout. General paint traversal, pointer routing and capture, focus, styling and docking are separate work.

### Editor workspace

`EditorStartup.cs` builds a pair of nested Splitters containing three dock windows. Outliner and Properties surround a central pane with Game View and Scene View tabs. The native editor retains the tree and paints the tabs, content and handles. Opening a game creates a new, unsaved scene with one Actor named Main Camera carrying a CameraComponent. Game View opens first and uses that camera. If no active scene camera is available, Game View shows a black background and the “No camera” label.

Scene View uses an editor-owned camera pose outside the Scene and Outliner. Hold the right mouse button within the view to look around and move with WASD. Space and Left Control ascend and descend along world Y. Release the button, press Escape or leave window focus to stop navigating. Both views render a directional procedural sky. Scene View also shows a world-space ground grid at Y = 0. The red X axis and blue Z axis cross at a gold origin marker, making camera translation and altitude changes visible.

Clicking an Actor in the Outliner highlights its row. Properties places the Active checkbox to the left of the name field in the Actor header. Click the name and type to replace it. Enter or clicking elsewhere applies the name and updates the Outliner. Escape discards the edit. Names retain their UTF-16 content. The editor displays unsupported glyphs as `?`. Below the Actor header, Transform is the first section. The native layout can add further component sections using the same section header and property rows. The C# startup registers the Transform property descriptor. For each selection the native descriptor creates a typed value handle that uses a weak reference to the Actor, reads a copy of its Transform and applies writes through `Actor::SetTransform`.

The editor supplies its module Assembly at startup. The registry enumerates reflected, constructible `PropertyDrawer` subclasses, creates one instance of each, and indexes them by their C++ value type. Duplicate claims for the same value type are registration errors. A Drawer builds rows for a supplied property handle and keeps any per-property state with those rows. The inspector explicitly exposes its properties. Type-based Drawer selection is independent of native member enumeration and serialization.

Each Properties row supplies a label and a list of numeric fields. The panel shares a width-dependent label column across rows and divides the remaining width among each row's fields. At narrower widths the label moves above its fields, which stay in one horizontal group. Each field is clipped to its own rectangle. Painting and pointer hit testing use the same row geometry, including during a splitter drag or window resize.

Numeric fields display component labels beside their value boxes. Click a value to type, or drag its label horizontally to preview a new value. A single unlabeled field uses the row label as its drag target. Releasing the mouse keeps the last preview. Escape or focus loss restores the pre-drag value. Signed and unsigned 8-, 16-, 32- and 64-bit integers use one unit per pixel and saturate at their type limits. Float and double fields use a per-field step, with 0.01 as the default. Transform rotation fields use one degree per pixel.

The default layout gives Outliner 26% of the workspace after the first splitter handle, and Properties 35% of the remaining space after the second handle. The workspace reserves 216 pixels for Properties when the splitter has room to meet both pane minima. The pointer uses the resize cursor over splitter handles and writable numeric labels, and keeps that cursor while dragging.

The C# configurator can register a managed layout override. When requested, it scans the EditorEngine Script assembly for `CustomPropertyDrawer` attributes, selects the drawer for the attached descriptor's value type, and copies its layout into the native inspector. The default workspace uses the reflected native drawer. Selection, repaint, live edits and rollback all execute natively after startup. This first layout API orders or omits existing native sections.

`TransformDrawer` builds the Position, Rotation and Scale rows. Rotation displays local Euler angles in degrees, applied in X, Y, Z order and stored as a quaternion. Click any numeric row and type a replacement. Valid values update the selected Actor as you type. Enter or clicking away keeps the current value. Escape restores the pre-edit value, including the original quaternion for rotation. Writes and restores read the live Transform before changing the edited part.

Pressing a handle captures the drag for that Splitter, even while the pointer is outside the handle. Motion updates its pane sizes. Release commits the ratio, and Escape, focus loss or window resize cancels the drag.

## Rendering

ColorBlock in Slate emits a fixed-size, top-left pixel rectangle with straight-alpha color. SlateCore defines the abstract SlateRenderer contract and prepares clipped draw data. SlateRhiRenderer owns the UI shaders and records two shader-generated triangles per prepared rectangle. SlateNullRenderer performs the same CPU preparation without a GPU target, retaining the most recently prepared draws for headless use. Engine records the Slate draws over the frame clear and presents once. ImageWidget in Slate supplies a texture rectangle; SlateRhiRenderer samples it with nearest/clamp filtering. CPU preparation clips both geometry and UV bounds, preserving draw order with ColorBlock. GlyphWidget supplies shared cached outlines and em-space source bounds. SlateRhiRenderer evaluates curves directly on the GPU; SlateNullRenderer retains and clips the same CPU draw data without GPU work. Glyphs use no bitmap/SDF atlas; see [Font.md](Font.md). TextBlock in Slate accepts String and prepares multiple outline draws using font metrics, advances, legacy kerning and explicit line breaks; see [Font.md](Font.md#textblock-string-layout) for UTF-16 handling and layout limits. UI vertex/index buffers, batching, automatic wrapping and general clipping remain future work.

GlyphWidget can also consume a size-specific FontFace::GetHintedOutline result. It retains the requested pixel-grid phase and rejects rescaling a hinted outline. Slate RGB is linear light with straight opacity; the Windows/Linux RHI presentation attachments provide sRGB encoding after linear blending. See [Font.md](Font.md) for the sixteen-row/horizontal-interval coverage algorithm and the small-size comparison grid.

## Shared ownership validation

Validated on 2026-11-21: HeaderTool's 11 tests passed, and Windows MSVC plus WSL Linux Clang each passed all 11 selected Widget-tree, TextBlock, Scene/Engine-owner, Actor and reflection checks across Debug/Release where parameterized. The expanded widget probe covers retained const/mutable/weak views, live detach/reparent, cycle/parent rejection, direct raw Destroy of a solely tree-owned child, subtree invalidation, child borrows outliving parents, cleanup reentry and final parent release from a child destructor. The Scene probe also verifies retained root Scene invalidation after explicit Engine shutdown and implicit Engine destruction without initializing a window.

During the diagnostic scene phase, GCC 14 ASan/UBSan with leak detection passed the widget probe with Object, ObjectReferencer, Widget, Panel and the probe instrumented. Both actual EditorEngine Debug builds passed visible-window pixel, FPS, resize x3, suspend/restore, camera movement, idle-wait and normal-close checks. Captures remain under ignored Artifacts/Tests/EditorSmokeTest/Windows/Debug and Linux/Debug. Windows Visual Studio and Linux VS Code editing projects were regenerated. These results describe the earlier native workspace.

## Game viewport UI

Engine owns a `GameViewport` for the active simulation scene and connects it before game
startup callbacks. Scene, Actor and Component expose nullable `GetGameViewport()` queries.
Detached actors and editor-only scenes have no game viewport. SlateCore stays independent
of Engine. Switching simulation scenes or stopping PIE destroys the previous viewport and
its remaining widget tree. Scene files do not serialize this runtime UI.

C++ game startup can call `GetGameViewport()->AddWidget(MakeShared<MyHud>())`.
C# game startup can call `GetGameViewport()!.AddWidget(new MyHud())`. `AddWidgetAtOrder`
accepts an explicit integer Z order, with higher values painted last and hit-tested first.
`RemoveWidget` detaches a live widget for reuse. Root widgets fill the viewport. Panels
arrange descendants normally. Rendering clips texture and glyph source coordinates to the
game surface. Editor Game View uses its content rectangle, including detached windows,
and standalone uses the client screen. UI remains available without a camera.

Widget supplies native `AppendDraws` and reflected scalar virtual input hooks
`OnPointerButton`, `OnPointerMove`, `OnKey`, `OnText` and `OnInputCanceled`.
C# subclasses can override the input hooks through existing proxy bindings. Pointer
coordinates are local to the receiving widget in backing pixels. Buttons and keys use
native MouseButton/Key ordinal values. A handled press captures pointer movement and
release, and gives keyboard focus. Returning false lets unhandled input reach gameplay.
Cancel input on focus loss, deactivation and removal. Text hooks receive Unicode scalars;
IME composition and a complete game TextBox integration are future work.

ColorBlock has a parameterless constructor and reflected SetSize/SetColor for lightweight
C# controls. Its paint implementation, TextBlock, ImageWidget and GlyphWidget implement
the common draw hook. Custom native widgets can emit draw data through AppendDraws.

TextBlock exposes a parameterless runtime constructor using the embedded Abel font at
24 backing pixels with white text. Its C# partial supplies `SetText(string)` through
the public ScriptText value mapping. Native callers can still construct TextBlock with
an explicit face, size and color. Slate owns the embedded default-font dependency so
standalone games use the same text path as editor-hosted Game View.
