# SlateCore widget foundation

SlateCore is a native UI module independent of Engine. Widget derives from Object and is polymorphic, noncopyable and nonmovable. Widget, Panel and general widgets use the existing reflection markers and generated metadata, enabling type/base-type/assembly queries. Panel strongly owns ordered children created with MakeShared, using SharedPtr<Widget>. AddChild takes and returns SharedRef<Widget> for a detached live widget; it accepts the caller's shared handle without consuming it. RemoveChild detaches and returns a live SharedPtr, or an empty reference when the widget is not a direct child. This is a reparenting operation, distinct from forced destruction. AddChild rejects invalid widgets, already parented widgets and ancestors, and failure preserves the caller's reference.

`LeafWidget` identifies widgets without children in the Slate tree. Concrete widgets such as TextBlock, ColorBlock, ImageWidget and ListView derive from it. A leaf can measure or paint its own contents. Use a Panel to attach and arrange a subtree.

GetChild and GetParent return borrowed views. Retain an existing live widget with AsRef; use AsPtr for nullable storage. The duplicate GetChildReference API has been removed. External WeakPtr values can observe expiration without retaining a widget. ClearChildren, Panel destruction and direct Object.Destroy invalidate child references regardless of strong counts. Destroying an attached widget immediately removes it from its Panel, including when the Panel holds its only strong reference. Parent pointers are cleared before releasing ownership, so an existing child Borrow may safely finish after its parent is physically gone. Destroying a nested Panel invalidates its subtree; merely detaching it preserves the live subtree.

Widget seals Object.OnDestroy to detach from its parent, then invokes the infrastructure DestroyChildren hook. Panel seals this hook to invalidate descendants; these are not user lifecycle callbacks. ClearChildren empties the live child list and detaches all entries before running destructors. Cleanup rejects AddChild, makes reentrant RemoveChild/ClearChildren harmless, and pins a MakeShared-owned Panel through the operation even if a child destructor releases or destroys it. Native destructors remain cleanup only, not gameplay mutation hooks. Child identity removal uses a cached pointer solely inside its owning entry, including during invalidation when SharedPtr.Get already returns nullptr; it is cleared with the entry and never used as proof of liveness.

Widget trees and borrowed pointers are confined to the owning UI thread. MakeShared returns SharedRef for new Object-derived instances, with SharedPtr used where ownership may be empty, including ColorBlock, ImageWidget, GlyphWidget and TextBlock. Legacy stack-root tests remain valid, but callers must keep such roots alive; no raw/stack adoption is supported. Engine owns its root Scene through SharedPtr and explicitly invalidates it on shutdown, failed initialization and destruction. Engine.GetScene exposes a retained reference, with a const pointee from const Engine; it returns empty after shutdown and initialization recreates a missing/invalid Scene.

## Layout

The host calls `Measure()` at the root to collect intrinsic sizes bottom-up, then `Arrange(bounds)` to assign rectangles top-down. Rectangles use root coordinates with finite, nonnegative extents. Measure and Arrange cache their results. Setters call InvalidateLayout with Measure for intrinsic-size changes or Arrange for allocation-only changes. Both propagate to ancestors, so a cached parent still visits a changed descendant. Panel insertion, removal, replacement and clearing invalidate measurement before child-change hooks. Custom widgets must invalidate when their layout inputs change. Arrange refreshes pending measurement and skips child arrangement when both the allocation and layout state are unchanged. HasPendingLayout lets hosts schedule layout and repaint after content changes. Reuse the measured values when only the allocated bounds change. Keep the tree unchanged during either pass. Panels assign geometry through their layout policy, and leaves such as TextBlock report their existing content sizes.

- `HorizontalBox` and `VerticalBox` share `BoxPanel`. Content slots reserve their desired main-axis sizes. Stretch slots divide the remaining space by positive weights. If space runs out, spacing is capped to fit and content sizes shrink proportionally. All slots fill the cross axis.
- `Overlay` layers children in insertion order. Its default slot fills the panel. `SetSlot` can align a child to the start, center or end of either axis and apply symmetric padding.
- `SizeBox` gives one child a desired width or height override. Use `-1` to measure an axis from the child. The child fills the allocation given to the box by its parent.
- `CanvasPanel` positions children in logical units relative to the panel. `SetSlot` assigns x, y, width and height, with `-1` selecting the child's desired size on either axis. The panel clips anything outside its allocation.
- `GridPanel` measures content-sized columns and rows and supports slots that span several cells. `UniformGridPanel` gives all columns the same width and all rows the same height. Both support spacing and cap slot indices and spans at 4096 tracks per axis. When space is tight, tracks shrink proportionally.
- `WrapBox` places children into rows or columns and wraps at the allocated extent. Set `PreferredWrapExtent` to measure against a preferred row width or column height. Zero measures a single line. Item and line spacing can differ.
- `ScrollBox` stacks children along its scroll axis and clips them to the viewport. A wheel over the box scrolls 48 logical units per step, with fractional steps supported. Precise trackpad events use their logical distance. Horizontal boxes also accept a vertical wheel when the event has no horizontal delta. Set `ScrollOffset` or call `ScrollBy` for programmatic scrolling. The offset clamps as content or the viewport changes.
- `Splitter` accepts up to two children. A lone child fills its bounds. For two children, it reserves an eight-pixel handle and divides the remaining space by ratio, constrained by the pane minima. When the minima cannot both fit, the panes share the available space in proportion to their minima. On a successful `BeginDrag`, the host captures the pointer and forwards movement, release and capture loss. Cancel restores the starting ratio. A change to the splitter's own bounds ends the drag and retains the last ratio.

C# modules that reference `libe.Slate` and `libe.SlateCore` can construct and configure the panels through generated bindings. Attach the child with `AddChild` before setting its slot. Replacing a native child with `ReplaceChild` keeps that slot's settings. Detaching or destroying a child removes its slot. The native host runs layout.

### Editor workspace

Properties numeric fields use the same caret positioning, Left/Right and Home/End navigation, Backspace/Delete and select-all editing as text fields. Click the value to edit text; drag its label to adjust the number. Releasing a drag, pressing Enter/Tab, clicking elsewhere or losing focus commits the latest valid value. Escape restores the original value, including the drawer's captured restore state. Partial numeric text is kept during editing; only finite, fully parsed values are applied. An incomplete value on commit leaves the latest valid value in place.

Right-click a tab button to close that tab, close the other tabs in its group, or close the tabs to its right. Actions target the clicked tab without activating it. Middle-click still closes a tab directly. Empty groups collapse, and registered windows remain available for reopening through Window.

Project-local layouts under `Artifacts/Editor/<Project>.<Platform>.layout` retain open tabs, active tabs, splitter ratios and placements for the main window and floating windows on normal main-window close. Build Settings is remembered as a utility window too. A placement stores the normal size and position, the maximized state (Zoom on macOS) and a point on the hosting display. Restore selects the closest available display to that point and fits the window to its bounds. Minimization and macOS full-screen Spaces are session state. Layouts saved before main-window placements were introduced still restore their tabs, splitters and floating windows. Register native and C# editor windows with stable IDs during Script startup, before the native workspace is configured. Registration makes a window available for restoration; it does not need to be opened by default. The next startup reopens saved registered windows, including custom windows, and keeps windows absent from the saved layout closed. Removed or unavailable IDs are skipped, and empty groups are collapsed without discarding the surviving layout. The former Script example window is no longer registered in production. Offscreen hosts can restore layouts without floating windows without creating OS windows.

`EditorWindow` derives from `LeafWidget` and provides the pane's drawing and lifecycle callbacks. `EditorTabGroup` manages tab titles, order and activation. Each tab's `EditorWindowHost` lays out the window and optional Slate content as siblings in the tab body. In C#, pass the content as the fourth argument to `RegisterWindow(id, title, window, content)`. The native `Register` overload accepts the same content. Registration requires a detached window and detached content. Moving a tab moves its live host and retains the pane and content. Closing detaches the host so the tab can be reopened. Moving a tab preserves its logical open state.

`EditorStartup.cs` builds a pair of nested Splitters containing three dock windows. Outliner and Properties surround a central pane with Game View and Scene View tabs. The native editor retains the tree and paints the tabs, content and handles. Opening a game creates a new, unsaved scene with one Actor named Main Camera carrying a CameraComponent. Game View opens first and uses that camera. If no active scene camera is available, Game View shows a black background and the “No camera” label.

Scene View uses an editor-owned camera pose outside the Scene and Outliner.
Hold the right mouse button within the view to look around and move with WASD.
Space and Q ascend and descend along world Y. Hold either Ctrl key to move at
one third of the normal speed. Release the right mouse button, press Escape or
leave window focus to stop navigating. Both views render a directional procedural
sky. Scene View also shows a world-space ground grid at Y = 0. The red X axis
and blue Z axis cross at a gold origin marker, making camera translation and
altitude changes visible.

With the pointer in Scene View, press **W** to move, **E** to rotate, or **R** to scale the selected Actor. Move uses world axes, XY/YZ/ZX plane handles, and a center handle for movement parallel to the screen. Rotate uses world-axis rings, an outer ring for screen-aligned rotation, and the interior for free rotation. Scale uses the Actor's local axes, paired-axis plane handles, and a center handle for uniform scaling. Properties follows drag previews. Release to apply the edit, or press Escape or lose focus to restore the original transform. Camera navigation and focused text fields retain their own keys.

Clicking an Actor in the Outliner highlights its row. Properties places the Active checkbox to the left of the name field in the Actor header. Click the name and type to replace it. Enter or clicking elsewhere applies the name and updates the Outliner. Escape discards the edit. Names retain their UTF-16 content. The editor displays unsupported glyphs as `?`. Below the Actor header, Transform is the first section. The native layout can add further component sections using the same section header and property rows. The C# startup registers the Transform property descriptor. For each selection the native descriptor creates a typed value handle that uses a weak reference to the Actor, reads a copy of its Transform and applies writes through `Actor::SetTransform`.

The editor enumerates the reflected assemblies linked into the target. It creates one instance of each constructible `PropertyDrawer` and indexes it by C++ value type. A drawer builds rows for a property handle and keeps per-property state with those rows. Duplicate claims for the same value type are registration errors.

Each Properties row supplies a label and a list of numeric fields. The panel shares a width-dependent label column across rows and divides the remaining width among each row's fields. At narrower widths the label moves above its fields, which stay in one horizontal group. Each field is clipped to its own rectangle. Painting and pointer hit testing use the same row geometry, including during a splitter drag or window resize.

Numeric fields display component labels beside their value boxes. Click a value to type, or drag its label horizontally to preview a new value. A single unlabeled field uses the row label as its drag target. Releasing the mouse keeps the last preview. Escape or focus loss restores the pre-drag value. Signed and unsigned 8-, 16-, 32- and 64-bit integers use one unit per pixel and saturate at their type limits. Float and double fields use a per-field step, with 0.01 as the default. Transform rotation fields use one degree per pixel.

The default layout gives Outliner 26% of the workspace after the first splitter handle, and Properties 35% of the remaining space after the second handle. The workspace reserves 216 pixels for Properties when the splitter has room to meet both pane minima. The pointer uses the resize cursor over splitter handles and writable numeric labels, and keeps that cursor while dragging.

The C# configurator can register a managed layout override. When requested, it scans the EditorEngine Script assembly for `CustomPropertyDrawer` attributes, selects the drawer for the attached descriptor's value type, and copies its layout into the native inspector. The default workspace uses the reflected native drawer. Selection, repaint, live edits and rollback all execute natively after startup. This first layout API orders or omits existing native sections.

`TransformDrawer` builds the Position, Rotation and Scale rows. Rotation displays local Euler angles in degrees, applied in X, Y, Z order and stored as a quaternion. Click any numeric row and type a replacement. Valid values update the selected Actor as you type. Enter or clicking away keeps the current value. Escape restores the pre-edit value, including the original quaternion for rotation. Writes and restores read the live Transform before changing the edited part.

Pressing a handle captures the drag for that Splitter, even while the pointer is outside the handle. Motion updates its pane sizes. Release commits the ratio, and Escape, focus loss or window resize cancels the drag.

### Component Inspectors

Each attached Component gets a Properties section. The default Inspector visits native `LIBEPROPERTY()` fields in base-first declaration order. It descends into reflected value structs and uses the registered property drawer or the standard number, checkbox, text, and inline float-vector drawers. Writes target the in-place field through a weak component reference. Use a custom Inspector when an edit must go through a setter, clamp a range, or update related fields.

A C++ editor module can declare a reflected, default-constructible `NativeComponentInspector` subclass. Return the target's `StaticType()` from `GetComponentType()` and add rows in `Build()`. `DrawDefault()` adds the reflected fields. The editor discovers and constructs these Inspectors through the target's assembly catalog. `CameraInspector` uses this path to keep the degree-based FOV control and validate near and far distances.

C# components can mark mutable fields and read/write instance properties with `[Property]`. The editor looks up a managed drawer using each member's declared type. The default drawers support `bool`, `int`, `float`, and `string`. A concrete, parameterless `ManagedPropertyDrawer<T>` in any Script assembly included in the editor target is discovered automatically for `T`. A custom drawer takes precedence over a built-in drawer. Two custom drawers for the same type are an error. A type without a drawer shows an explanatory label.

```csharp
using libe;

public readonly record struct Distance(float Meters);

internal sealed class DistanceDrawer : ManagedPropertyDrawer<Distance>
{
    public override void Build(ComponentInspectorLayout layout, string label, Func<Distance> read,
        Action<Distance> write)
    {
        layout.AddProperty($"{label} (m)", () => read().Meters, meters => write(new Distance(meters)));
    }
}
```

An annotated `Distance` member uses this drawer automatically. Store per-row state in the delegates created by `Build()` because a drawer instance is shared. Use `read()` inside a write delegate when updating one part of a composite value so other parts retain their current values. The controls supplied by `AddProperty()` handle editing and cancellation.

Add custom Inspectors in an editor Script module included in the target. The registration attribute names the Component type and the nearest matching type wins. Duplicate declarations for the same target within one language are errors. A managed custom Inspector can use `DrawDefault()` to include the selected native Inspector together with the annotated C# members.

```csharp
using libe;

[CustomComponentInspector(typeof(CameraComponent))]
internal sealed class LensInspector : ComponentInspector
{
    public override void Build(ComponentInspectorLayout layout)
    {
        layout.AddHeading("Camera settings");
        layout.DrawDefault();
    }
}
```

Use the layout during `Build()`. Values supplied to `AddProperty()` use the same native editing controls and cancel handling. Their read/write delegates run on the editor thread while the section is displayed. `[Property]` controls Component Inspector exposure. On a C# Actor it also marks state for [scene persistence](Serialization.md#script-actor-properties).

## Geometry and paint context

Widget retains SlateGeometry alongside the existing logical root-coordinate bounds. LocalSize uses logical units. Origin, ClipRect, and pointer positions use output pixels. Scale is a finite positive accumulated DPI scale. LocalToRoot and RootToLocal convert points, and MakeChild composes a logical child offset with its parent transform. GetVisibleBounds intersects the allocated output bounds with the inherited clip. Each widget bounds its descendants' visible area.

Hosts can call ArrangeGeometry on a detached root to supply logical size, output origin, DPI scale and output clip. Descendant Arrange calls retain the existing logical-root-coordinate panel contract and derive geometry automatically. Transform and clip changes participate in the arrangement cache identity even when logical bounds remain unchanged. Subsequent Arrange calls on that root retain the explicit output transform and clip. Call ArrangeGeometry again to update them.

SlatePaintContext appends transformed, clipped rectangles to the existing draw list. WithClip intersects an additional output clip. AddRect accepts local float bounds and preserves texture/glyph source coordinates when clipping. AddRootRect bridges existing output-pixel draws. The current integer rectangle format snaps the visible area inward to whole pixels and clips negative output coordinates. Subpixel rasterization and nonrectangular clipping are future work.

Widget exposes virtual Paint(SlatePaintContext&). ColorBlock, ImageWidget, GlyphWidget, TextBlock, ListView and TextBox implement this contract. Editor tree traversal invokes it for leaves, tab groups and EditorWindow, whose Paint forwards to its PaintContent override. Custom editor painters receive SlatePaintContext rather than mutable draw-list storage. The host retains the final vector and paint cache.

WithGeometry binds the context to a widget geometry and its logical layout origin. AddLayoutRect and WithLayoutClip adapt existing root-logical editor layout calculations to that transform. AddRootRect is reserved for already projected output pixels such as the scene gizmo. WithOpacity creates a derived context without editing previously emitted draws. TextBlock's context entry emits glyph-local bounds directly and preserves negative overhang until output clipping. Its older origin-based borrowed-span API remains available for existing callers.

Widget.ContainsPoint, ContainsRect and RootToLayout provide shared clip-aware hit testing and logical-coordinate conversion. ListView, Splitter, tabs, Outliner rows, Project Browser controls and Properties field/action lookup use these contracts. Project Browser's detached internal widgets inherit their owner geometry through ArrangeGeometry with a logical layout origin. Generalized event routing remains future work.

### TreeView drop targets

Pass output-pixel coordinates to `TreeView::FindDropTarget` during a drag.
It reports the hovered item, its indentation depth at the pointer and the
`Before`, `On` or `After` zone. An empty item identifies space below the rows.
The host owns drag capture and model rules. Pass the accepted target to
`SetDropIndicator` for a row marker or insertion line and clear it on cancel
or release. Recompute the target after scrolling and on release.

## Partial paint caching

Use Widget.PaintTree as the cached tree entry point. Paint is the uncached virtual content hook; PaintOverlay records decorations after children. Splitter uses the overlay hook for its handle. The traversal preserves Panel child insertion order.

Each widget retains its own prepared content and overlay draws. InvalidatePaint marks that widget's drawing dirty and propagates a subtree-dirty flag to ancestors. Dirty ancestors visit their direct children, while unchanged branches skip cache generation. A paint-only child change reuses the ancestor's own content. The final frame collects retained records in tree order. This collection copies records into the existing renderer input vector; it does not rerun unchanged widget painting or retain a flattened copy at every ancestor.

Cache identity includes effective geometry, inherited clipping, logical layout origin and opacity. Layout setters invalidate their own painting; changed allocations invalidate affected children as arrangement reaches them. A panel that is arranged again also refreshes its own drawing, which may depend on child bounds. Panel mutations invalidate ordering through the same path. Text, list selection/scroll, text input and splitter drag changes invalidate the owning widget. Custom widget setters and C# code can call InvalidatePaint explicitly when their drawing inputs change. Hidden editor tabs retain caches and rebuild against their new geometry when shown.

Custom drawing publishes new buffers only after content and overlay recording succeed. Failure leaves the previous buffers retained and the path dirty for retry. Invalidation requested during painting remains pending for the next call. Keep the tree unchanged during cache generation and collection. Cached draws retain texture and outline references, and explicit Widget destruction releases its buffers. Texture pixel updates keep the existing draw-resource contract and are observed at submission.

Editor windows, tab groups and generic children use this traversal. Properties refresh, Outliner rows and selection, Project Browser actions and scene gizmo changes invalidate their corresponding widgets. Window-level toolbar, menu and docking feedback are composed outside subtree caches. The existing whole-frame draw vector remains reusable when no window or widget drawing is dirty. This is a CPU draw-data cache; rendering still submits the current frame through the existing RHI path.

## Window DPI

WindowSurface.DpiScale reports output pixels per logical UI unit for each window. Engine passes it to EngineOverlay.Arrange. The editor divides backing dimensions by this scale and supplies root Geometry for both the workspace and window-level controls. Main and floating windows compare the complete geometry, so a scale-only change also reflows and repaints. Pointer events stay in backing pixels. Menu placement and hit testing, viewport rectangles and IME candidate anchors use the same transform. Active splitter, camera-look and tab drags end when their window geometry changes; scale changes also cancel active Properties edits.

Windows creates Per-Monitor V2 windows and applies the suggested WM_DPICHANGED rectangle. GetDpiForWindow selects their current scale. macOS reads each NSWindow backingScaleFactor alongside backing-pixel surface dimensions. The existing Cocoa pointer conversion already supplies backing pixels.

The X11 backend uses Xft.dpi when explicitly configured. Otherwise, RandR 1.5 monitor pixel and millimetre sizes select a scale for the monitor with the largest window overlap, limited to 1–4. Missing monitor information falls back to 1. Configure, RandR and root resource-property changes refresh the cached scale. Xft.dpi is a desktop-wide preference. Physical monitor metadata is a fallback and cannot reconstruct every compositor's fractional or per-monitor logical scaling policy. Native Wayland integration is future work. Linux builds require the Xrandr development library in addition to X11.

TickOffscreen accepts an optional dpiScale for host-independent scale-transition verification. The editor regression exercises a scale-only change and 2x drawing/input, then returns to 1x.

## Rendering

ColorBlock in Slate emits a fixed-size, top-left pixel rectangle with straight-alpha color. SlateCore defines the abstract SlateRenderer contract and prepares clipped draw data. SlateRhiRenderer owns the UI shaders and records two shader-generated triangles per prepared rectangle. SlateNullRenderer performs the same CPU preparation without a GPU target, retaining the most recently prepared draws for headless use. Engine records the Slate draws over the frame clear and presents once. ImageWidget in Slate supplies a texture rectangle; SlateRhiRenderer samples it with nearest/clamp filtering. CPU preparation clips both geometry and UV bounds, preserving draw order with ColorBlock. GlyphWidget supplies shared cached outlines and em-space source bounds. SlateRhiRenderer evaluates curves directly on the GPU; SlateNullRenderer retains and clips the same CPU draw data without GPU work. Glyphs use no bitmap/SDF atlas; see [Font.md](Font.md). TextBlock in Slate accepts String and prepares multiple outline draws using font metrics, advances, legacy kerning and explicit line breaks; see [Font.md](Font.md#textblock-string-layout) for UTF-16 handling and layout limits. UI vertex/index buffers, batching, automatic wrapping and general clipping remain future work.

GlyphWidget can also consume a size-specific FontFace::GetHintedOutline result. It retains the requested pixel-grid phase and rejects rescaling a hinted outline. Slate RGB is linear light with straight opacity; the Windows/Linux RHI presentation attachments provide sRGB encoding after linear blending. See [Font.md](Font.md) for the sixteen-row/horizontal-interval coverage algorithm and the small-size comparison grid.

## Shared ownership validation

Validated on 2026-11-21: HeaderTool's 11 tests passed, and Windows MSVC plus WSL Linux Clang each passed all 11 selected Widget-tree, TextBlock, Scene/Engine-owner, Actor and reflection checks across Debug/Release where parameterized. The expanded widget probe covers retained const/mutable/weak views, live detach/reparent, cycle/parent rejection, direct raw Destroy of a solely tree-owned child, subtree invalidation, child borrows outliving parents, cleanup reentry and final parent release from a child destructor. The Scene probe also verifies retained root Scene invalidation after explicit Engine shutdown and implicit Engine destruction without initializing a window.

During the diagnostic scene phase, GCC 14 ASan/UBSan with leak detection passed the widget probe with Object, ObjectReferencer, Widget, Panel and the probe instrumented. Both actual EditorEngine Debug builds passed visible-window pixel, FPS, resize x3, suspend/restore, camera movement, idle-wait and normal-close checks. Captures remain under ignored Artifacts/Tests/EditorSmokeTest/Windows/Debug and Linux/Debug. Windows Visual Studio and Linux VS Code editing projects were regenerated. These results describe the earlier native workspace.

## Basic controls

Slate provides Button, CheckBox, Slider, IntSlider, Border and Spacer. They are reflected Objects using the same layout, Geometry, clipping and partial-paint cache as other widgets.

- Border accepts one child. SetPadding(horizontal, vertical) reserves symmetric logical padding; SetBackground supplies a native straight-alpha color array. Padding compresses when space runs out.
- Button inherits Border. Its child supplies text, an image or a layout containing both. Normal, hovered, pressed and disabled states affect its background. Default padding is 8 by 4, with a minimum desired size of 32 by 24. Override OnClicked in C++ or C# for actions.
- CheckBox inherits Button, draws a square indicator and allows an optional child label. Activation toggles Checked, then invokes OnCheckedChanged(bool). An OnClicked override must call its base implementation to retain toggling.
- Slider edits a float and defaults to the continuous range [0, 1]. IntSlider edits a signed int and defaults to [0, 1] with a step of one. SetRange(minimum, maximum, step) requires finite, ordered bounds and a nonnegative step for Slider or a positive step for IntSlider. For Slider, zero selects continuous input. Values clamp and snap to the closest step measured from the minimum. The maximum is always selectable, even when the step does not divide the range evenly.
- The sliders report user edits through their typed OnValueChanged callbacks. CancelDrag restores the starting value and reports that change. EndDrag, disabling, or changing the range ends and commits a drag. Range changes clamp and snap the current value for the new range. Programmatic SetValue, SetRange and SetChecked do not invoke change callbacks.
- Spacer draws nothing and supplies its desired size through SetSize. A zero-size Spacer in a box stretch slot consumes remaining space.

Input routing remains explicit, as for Splitter. Button.BeginPress accepts output-pixel coordinates and returns true to request capture. Forward MovePointer and EndPress even outside the widget. Moving outside and back before release permits activation. Forward hover movement without capture too, including movement outside so the highlight clears. CancelPress handles capture/focus loss and geometry changes. Activate supports keyboard or accessibility activation and respects Enabled. Slider uses BeginDrag, DragTo, EndDrag and CancelDrag with the same capture convention; captured movement beyond the track clamps. The host chooses commit or cancel on focus/capture/geometry loss. These widgets do not install OS capture or a tree-wide input/focus dispatcher.

Primitive setters, input methods and virtual action callbacks have generated Script bindings. Styling with Border.SetBackground currently uses the native color array. A C# subclass can override OnClicked or OnCheckedChanged, and use AddChild to supply a label. Native activation reaches those managed overrides. Callbacks execute synchronously on the UI thread; retain the receiver through routed calls. Do not mutate the tree during layout or painting. Setters invalidate their owning widget; unchanged setters preserve caches. Content follows ordinary Panel ownership and can be detached and reparented.

## Game viewport UI

Engine owns a `GameViewport` for the active simulation scene and connects it before game
startup callbacks. Scene, Actor and Component expose nullable `GetGameViewport()` queries.
Detached actors and editor-only scenes have no game viewport. SlateCore stays independent
of Engine. Switching simulation scenes or stopping PIE destroys the previous viewport and
its remaining widget tree. Scene files do not serialize this runtime UI.

C++ game startup can call `GetGameViewport()->AddWidget(MakeShared<MyHud>())`.
C# game startup can call `GameViewport!.AddWidget(new MyHud())`. `AddWidgetAtOrder`
accepts an explicit integer Z order, with higher values painted last and hit-tested first.
`RemoveWidget` detaches a live widget for reuse. Root widgets fill the viewport. Panels
arrange descendants normally. Rendering clips texture and glyph source coordinates to the
game surface. Editor Game View uses its content rectangle, including detached windows,
and standalone uses the client screen. UI remains available without a camera.

Widget supplies cached `Paint(SlatePaintContext&)` drawing, a compatibility `AppendDraws` hook and reflected scalar virtual input hooks
`OnPointerButton`, `OnPointerMove`, `OnPointerWheel`, `OnKey`, `OnText` and `OnInputCanceled`.
C# subclasses can override the input hooks through existing proxy bindings. Pointer
coordinates are logical units local to the receiving widget, using its Geometry. Buttons and keys use
native MouseButton/Key ordinal values. A handled press captures pointer movement and
release, and gives keyboard focus. Returning false lets unhandled input reach gameplay.
Game View, standalone HUDs, and editor panels route wheel input through `Widget::RoutePointerWheel`.
The event's client position selects candidates with clip-aware hit testing. The router visits front layers
and descendants first. A ScrollBox at its limit yields the event to the next candidate or its enclosing
ScrollBox. The wheel event leaves focus and pointer capture alone.
Cancel input on focus loss, deactivation and removal. Text hooks receive Unicode scalars;
IME composition and a complete game TextBox integration are future work.

ColorBlock has a parameterless constructor and reflected SetSize/SetColor for lightweight
C# controls. Its paint implementation, TextBlock, ImageWidget and GlyphWidget implement
the common draw hook. Custom native widgets can emit draw data through AppendDraws.

TextBlock exposes a parameterless runtime constructor using the embedded Noto Sans font at
24 backing pixels with white text. C# uses the `Text` get/set property through
the public String return and ScriptText input mappings. Native callers can still construct TextBlock with
an explicit face, size and color. Slate owns the embedded default-font dependency so
standalone games use the same text path as editor-hosted Game View.

### Gameplay mouse buttons

In native C++, query the game viewport from a simulation tick in the standalone player or Play in Editor.

```cpp
if (const auto viewport = GetGameViewport())
{
    const bool pressed = viewport->WasMouseButtonPressed(libe::MouseButton::Left);
    const bool held = viewport->IsMouseButtonDown(libe::MouseButton::Left);
    const bool released = viewport->WasMouseButtonReleased(libe::MouseButton::Left);
    UpdateToolInput(pressed, held, released, deltaTime);
}
```

The viewport publishes each edge for one simulation tick. Multiple reads in that tick return the
same edge. A press and release between ticks make both edges visible with the held state false.
UI-consumed presses and the press that enters mouse look are excluded. An ordinary release ends a
held gameplay button even outside the viewport. Capture cancellation, lost focus, viewport geometry
changes and EndPlay clear the held state and pending edges without publishing a release.
A new press must reach gameplay before the button becomes held again.

### Game UI integration with cached widgets

GameViewport arranges its layers using the host Geometry, including DPI, output origin and clipping. Each Z-ordered layer uses PaintTree; unchanged layers retain their drawing data. HasPendingViewportPaint exposes structural/layout/descendant changes without requiring a repaint merely because a viewport exists. Existing AppendDraws overrides are adapted by Widget.Paint from logical layout coordinates into the paint context. New native widgets should override Paint directly. Game UI remains owned and updated on the owner thread; render packets copy prepared draw records and retain immutable resources for the render worker.

Button, CheckBox and both sliders implement Widget's routed pointer, keyboard and cancellation hooks. GameViewport routes hover as well as capture and focus. A focused button activates on Space/Enter release. A focused slider advances with Left/Right by one configured step or 1% of a continuous range, and jumps to its bounds with Home/End. A Geometry change cancels active viewport input. The explicit BeginPress/BeginDrag APIs remain available to other hosts. Build Settings uses the same context, clipped list Geometry and cache invalidation for selection, status and build-state updates.

Games can enable `GameViewport.MouseLookEnabled` to capture an unhandled right press in Game View or the standalone player. The host sends relative motion from the owning window and restores the cursor when the button is released. `ConsumeMouseLookDelta()` returns the accumulated motion in logical pixels and clears it. Escape, focus loss, viewport geometry changes and ending Play cancel the capture. While looking, gameplay pointer presses use the original right-press position within the viewport.
