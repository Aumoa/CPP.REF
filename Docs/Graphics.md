# RHI rendering and swapchain bootstrap

RenderCore's RenderContext owns a window-backed RhiDevice and RhiSwapchain and selects D3d12Rhi on Windows, VulkanRhi on Linux and Android, or MetalRhi on macOS and iOS. Each WindowRenderer records scene draws for its visible RenderViews, then composes Slate and presents once. SlateCore defines the SlateRenderer contract and SlateRhiRenderer owns the UI shaders. The desktop editor opens Game View by default. [SharedScene](NativeBuild.md#shared-native-game) uses this path on desktop and mobile. For standalone mobile RHI probes, Launch owns the device and swapchain directly.

RHI exposes a narrow generic pipeline and frame command contract. Each pipeline supplies its compiled shaders, optional immutable float3 position/color vertices with opt-in float3 normals, and a straight-alpha blending choice. RhiFrame records CPU draw commands for both window and offscreen targets. BeginFrame starts recording, Draw appends validated commands in order, and CancelFrame discards unsubmitted commands. The window target submits and displays with Present; the desktop offscreen target submits and reads back with ReadPixels. Call Draw only while a frame is active. This precondition is diagnosed with check when DO_CHECK is enabled. A device-backed RhiPipeline is owned by its renderer; recorded commands retain a shared reference through submission or cancellation. Targets reject pipelines belonging to another device. On D3D12 a submitted slot retains the pipeline through GPU completion, so dropping the renderer reference does not drain the queue.

## Static meshes

`StaticMeshComponent` holds a nullable `StaticMesh` reference and uses its Actor's Transform. Engine visits active Actors and provides their meshes and transforms to RenderCore. Each view uses its own camera and the same scene lighting. On first use, the renderer expands the indexed positions and normals into immutable GPU data and fills in the current default base color. Meshes without normals get flat face normals generated during that upload. The renderer shares the cached GPU data across instances and releases it when the asset expires. UV0 and Color0 remain available on the asset for material support. Scene View picking reads only positions and indices.

`DirectionalLightComponent` stores linear RGB color and intensity. Its Actor's local -Z is the direction in which light travels. Engine takes the first light on an active Actor in scene traversal order and passes its direction and radiance to RenderCore by value. The Outliner can create a Directional Light, and Properties exposes its direction through Actor Rotation and its strength through Intensity.

The opaque geometry pass rasterizes meshes into one RGBA32F G-buffer per frame target. The texel stores a world normal in octahedral form, packed linear RGB8 albedo, and device depth. The pass clears depth to a negative sentinel in the G-buffer and uses a separate forward depth attachment for visibility. Each view records meshes into its own viewport rectangle. Deferred Lighting draws one screen triangle per view, discards uncovered pixels, and evaluates Lambert diffuse lighting and ambient light. Sky and the editor grid appear behind the resolved opaque pixels. Slate draws after the resolve. Window and offscreen targets share the same pass encoder in each backend.

### Runtime dynamic meshes

For editable opaque geometry, create one `DynamicMeshSection` per independently
replaceable triangle list. Supply local positions, triangle indices, optional UV0,
and one 32-bit source ID for each indexed vertex. Sections sharing IDs use the
same local coordinates and should have the same world transform. Use distinct IDs
at hard edges. UVs can differ across a smooth seam. The surface derives normals
by summing unnormalized face cross products across all sections sharing each ID.
It ignores input normals and uses zero for a degenerate fan.

```cpp
// sections is a std::vector<DynamicMeshSection>. Keep surface on the owner thread.
auto surface = MakeShared<DynamicMeshSurface>(std::move(sections));
left->SetDynamicMesh(surface, 0);
right->SetDynamicMesh(surface, 1);

auto update = surface->BeginUpdate();
if (replaceLeft)
{
    update.ReplaceSection(0, std::move(newLeft));
}
update.SetHeights(edits); // std::span<const HeightFieldEdit>, absolute local Y
if (!update.Commit())
{
    // The owner expired or another transaction advanced the surface.
    return;
}
```

- The constructor establishes a fixed section count. Recreate and rebind the
  surface when restoring a different ID space. Calling `SetMesh` clears the
  dynamic binding. `GetMesh` returns null for dynamic geometry. Recreate this
  runtime binding after scene load. Scene picking reads the current positions.
- Each setter consumes its inputs synchronously. A transaction replaces sections
  first, then applies edits in call order. `SetPositions` accepts a span of
  `DynamicMeshPositionEdit` with absolute local XYZ. A height edit changes only Y.
  IDs must be referenced by the resulting triangles. Shared positions must agree
  or be resolved by edits in that transaction. Invalid data throws before
  publication. Discarding a transaction has no effect.
- Frame capture retains immutable snapshots. `Source` holds the topology and
  original channels. Current positions and normals are stored by triangle corner
  in 32-entry pages. Edits copy only changed pages and expand conservative bounds.
  Each consumer compares page revisions with its own completed upload revision.
  Skipping a packet needs no special acknowledgement. Replaying an older packet
  refreshes the whole section. No per-frame history accumulates on the surface.
- `RhiDeviceInfo::SupportsDynamicMeshUpdates` enables the D3D12 path.
  Set `section.PreferCompute` before constructing or replacing the section.
  With `false`, adjacent dirty pages are coalesced into copies to a persistent
  default-heap buffer. Each uploaded corner costs a 36-byte vertex and a
  16-byte ray normal. Both paths use this full format for initial geometry
  and out-of-order replay.
- With `PreferCompute = true` (the default), initialization also uploads a
  4-byte link per expanded corner. Each chain visits all corners of one
  source ID in this section, in triangle order. Subsequent edits send the
  head index and final XYZ once per changed chain (16 bytes, including
  normal-only changes). A position dispatch scatters to all copies. After a
  UAV barrier, a second dispatch computes area-weighted normals and writes
  both the raster and ray streams. It reads the CPU normal for a shared
  boundary (12 extra bytes), so other sections need not be resident. A
  normal-only section skips the position dispatch. UVs remain untouched.
  The CPU still derives snapshot normals for change detection, shared
  boundaries, fallback and replay. This path reduces upload traffic and
  adds compute work. Measure both paths on the target scene.
- Position changes request BLAS refit on the next ray use. Normal-only edits
  update shading without touching the BLAS. Replacing a section creates a new
  buffer and BLAS for that section. A changed ray-table layout can still require
  repacking the scene table. TLAS construction follows the existing scene path.
  Vulkan and Metal cache a full expansion per changed section snapshot.
- Enable the GPU profiler to inspect `DynamicMeshUploadBytes`,
  `DynamicMeshInitializations`, `DynamicMeshComputeEdits`, `DynamicMeshBlasBuilds`
  and `DynamicMeshBlasRefits` on D3D12. Upload bytes count written staging
  data, including initial links, packed normals and sparse updates. Compute
  edits count source chains per section, including affected neighbors.
  `StaticMeshBlasBuilds` and `StaticMeshBlasInputBytes` count newly built
  static BLAS and their vertex inputs, excluding skinned geometry. The latter
  only describes uploads when each input is newly allocated in that frame.
  Ray-table headers and static rows are measured separately by
  `RaySurfaceUploadBytes`. Device-local copies are excluded.

### Camera-relative mesh visibility

Static and skeletal mesh components support one runtime rule for a specific
`CameraComponent`. The rule applies to every view created by that component.

```cpp
upperBody->SetViewVisibility(playerCamera, firstPerson ? libe::MeshViewVisibility::HiddenInCamera
    : libe::MeshViewVisibility::Default);
heldTool->SetViewVisibility(playerCamera, libe::MeshViewVisibility::OnlyInCamera);
```

- `Default` uses normal visibility in all views. Pass `nullptr` to clear the camera association.
- `HiddenInCamera` skips direct color, depth and outlines for the matching camera.
  Other views, shadow maps and world ray queries still use the mesh and its current
  skin pose. Screen-space effects only see surfaces in the current view's buffers.
- `OnlyInCamera` records direct geometry for the matching camera. It excludes the
  mesh from world shadow maps and lighting/reflection rays. SSR and SSAO also skip
  its opaque G-buffer pixels when looking for hits and occluders. The mesh itself
  uses the normal material, lighting and depth tests in its view.

Set the rule on the scene's owner thread. Each call replaces the previous rule
and takes effect on the next frame capture. The component holds a weak camera
reference. When the camera expires, a hidden mesh is visible in all views and a
camera-only mesh is invisible. A view created directly from a plain `Camera`
matches neither rule's camera. Set these runtime rules after resolving the
camera in gameplay setup. Use scene and physics APIs to control picking and
collision separately.

Opaque meshes and raster overlays apply the rule independently of the world
translucency method. When the subset of visible views differs for a visible
world-translucent mesh, the renderer sorts and draws world translucency per
view in raster. World transparency can use its shared RT path when the submitted
translucent meshes are visible in every view.

### Per-component ray visibility

For short-lived debris, call `mesh->SetVisibleInRayTracing(false)` on the
`StaticMeshComponent` when creating the pool. In C# use
`mesh.VisibleInRayTracing = false;`. Read it with `IsVisibleInRayTracing()`
in C++. New components default to true. The runtime flag survives activation
and mesh replacement (including dynamic sections). It is captured with the
frame, so it never edits a shared asset or changes an earlier snapshot.
Reapply it on scene creation or reload. Set true to restore normal eligibility.
Camera filters and actor activity still apply.

The shared RenderCore path omits the component from the ray scene, including
its overlay hits and projected decals on it. It cannot block RT shadows or AO,
or be hit by reflection or transmission rays. Raster surfaces can still receive
lighting and appear in screen-space effects. This does not change shadow maps,
SSAO or SSR on non-RT devices. When camera transparency uses rays, excluded
translucent meshes draw as a raster layer after the ray composite with opaque
depth testing. They do not interleave by depth with traced transparent layers.
Keep ray visibility on when that ordering matters.

D3D12 reports `RayInstanceCount` (including cached entries) and
`RaySurfaceUploadBytes` in the enabled GPU profiler. Changing membership can
rebuild the TLAS once. Recycling excluded effects with an otherwise unchanged
ray scene should leave the count stable and upload zero ray surface bytes.
Direct draws, material uploads and raster vertex processing still cost work.

### Projected decals

`ProjectedDecalComponent` applies unlit color from a world-space projection
box to an opaque `StaticMeshComponent` in the same scene. Create one on an
active actor and keep it while the target mesh changes. In this example, the
caller has already chosen a point and a rotation for the projector.

```cpp
const auto decal = previewActor->AddComponent<libe::ProjectedDecalComponent>();
decal->SetReceiver(receiver);
decal->SetMaterial(libe::ProjectedDecalMaterial
{
    .Tint = libe::Vector4f(0.15f, 0.8f, 0.7f, 0.75f),
    .Texture = scene.LoadColorTexture(textureGuid),
});
decal->SetEnabled(decal->SetProjection(libe::Transformf
{
    .Position = center,
    .Rotation = rotation,
    .Scale = libe::Vector3f(halfWidth, halfHeight, halfDepth),
}));
```

The projection box uses the transform in world coordinates, with positive scale
giving its half-extents in world units. Texture axes follow local +X to the
right and +Y toward the top. Local Z bounds the projection depth. A missing
texture gives solid coverage inside the box. Texture RGB is decoded as sRGB and
its straight alpha multiplies the tint's alpha. An invalid projection setter
returns false and keeps the last valid transform.

Set these runtime values on the scene owner thread after loading the scene or
entering Play. The receiver is a weak reference to the component. Assigning a
new mesh to that component updates the projection on the next captured frame.
Removing the receiver, turning it off through its actor, or hiding it in a
camera also hides the decal for that view. Captured frames retain the mesh,
projection and texture they used at capture time. The component's runtime
projection, material and receiver are configured by code.

The renderer redraws the selected static receiver's existing geometry and
blends into HDR scene color where fragments are inside the box and match
the opaque depth. It leaves the depth and surface material unchanged. Overlapping
decals blend in scene traversal order. Screen-space refraction samples this
opaque scene snapshot. In RT transparency, `SampleSceneTransmission` composites
the same decal layers at the opaque hit in world space, including receivers
outside the camera viewport. Nearer opaque geometry terminates the ray before
it reaches a decal receiver. The ray path uses the shared color texture atlas
for masks and texture colors. Shadow, AO and secondary reflection hit shading
use the underlying receiver surface.

Keep the same immutable `ColorTexture` when toggling a projector with
`SetEnabled`. Supply a new image object to replace its pixels, even for the
same asset GUID. The renderer holds weak image identities. Only active
projections enter the hit table, so a cached mask cannot keep a decal visible.

The packed RGBA8 atlas reserves about one eighth of its rows for additions
(at least one row when possible, up to 1 MiB and the device limit).
A miss appends all new images in one rectangular update of unused rows.
This preserves offsets and pixels referenced by earlier draws. Running out
of rows, retaining over 2 MiB beyond the active payload (including padding
and slack), or retaining over 256 inactive images triggers a fresh dense
pack of the current set. Admission still uses the full device limit.
These bounds apply when preparing the current atlas. Previously recorded
frames may retain older GPU textures until their commands complete.

D3D12 can reuse the static vertex rows while projectors move and the table layout
stays stable. Changing the number of active projections can change the layout.

### Directional shadows

The renderer prefers inline ray queries when available. A separate ray pass
is used on devices that expose ray tracing through a pipeline or compute kernel.

| Backend | Inline path | Separate ray pass |
| --- | --- | --- |
| Direct3D 12 | DXR 1.1 and Shader Model 6.5 | DXR 1.0 `DispatchRays` |
| Vulkan | `VK_KHR_ray_query` | `VK_KHR_ray_tracing_pipeline` and `vkCmdTraceRaysKHR` |
| Metal | `supportsRaytracingFromRender` | `supportsRaytracing` and a compute kernel |

Both Vulkan paths require Vulkan 1.2, buffer device address, and acceleration
structures. Instances with a zero scale component stay out of the acceleration
structure. Each mesh caches its bottom-level acceleration structure. The frame target shares one top-level acceleration structure across its views and rebuilds it when mesh membership or transforms change. The shader reconstructs world position from depth, then traces 16 disk samples toward a directional light with a default angular radius of 0.5 degrees.

Ray shadows cover opaque static meshes and the first Directional Light.
Docked views share one acceleration structure and use their own clip transforms.
Each floating native window renders with its own device and frame target.
With neither ray path available, requested ray effects use Shadow Map, SSAO,
and SSR respectively. Disabled effects stay disabled.

Depth reconstruction uses a double-precision CPU inversion of each view's
world-to-clip matrix before uploading float constants. Primary Shadow, AO and
reflection origins add a normal offset based on the normal-projected derivative
of reconstructed position with respect to device depth, in addition to their
close-range offset. This accounts for several float depth steps instead of
letting distant receivers trace from beneath their own surface. Secondary
reflection hits retain their hit-position offset; they are not reconstructed
from device depth. The G-buffer and depth attachment still use forward depth;
this correction does not improve depth-buffer visibility precision or replace
a future reversed-depth design.

### Frame pass organization

Window and offscreen targets execute the same ordered phases:

1. **GBuffer** rasterizes opaque geometry and records its depth.
2. **Shadow** records directional visibility; Shadow Map first rasterizes shared light-space depth.
3. **AO** records ambient visibility into a second dedicated texture.
4. **Reflection** records screen-space or single-bounce ray reflections into a radiance texture.
5. **Scene composition** draws the background, resolves lighting, and blends translucent surfaces in linear HDR.
6. **Tone Mapping** meters HDR scene color for auto exposure, composites bloom and lens flare, and resolves exposed color to SDR.
7. **Anti-aliasing**, when enabled, processes the tone-mapped scene with SMAA.
8. **Overlays / Slate** draws the editor's selection outline and UI over the resolved scene.

Scene View can outline the editor selection over the resolved scene. Its G-buffer
marks visible pixels of the selected Actor's meshes in the packed albedo value.
The outline reads neighboring pixels and their depth within the view to avoid
drawing through foreground geometry. It is evaluated inside the projected mesh
bounds, after SMAA and before Slate, and skipped when the view has no selected meshes.

Scene composition draws the background and resolves deferred lighting. It filters Shadow and AO using the same 5 × 5
geometry-aware weights and combines their results with Reflection. Composition
performs no ray tracing. Disabled effects skip their queues and composition reads;
Shadow/AO become neutral visibility, and No Reflection adds no surface or sky reflection.

`RhiFramePasses` owns the G-buffer, ordered lighting-effect, scene-color, postprocess and overlay
command queues plus shared ray instances. `RhiLightingEffect` identifies the output
of each effect pipeline; `RhiColorPass` selects scene-color or display overlay commands.
All views of a target use the same settings, while different effects may mix
graphics and ray dispatch. Each effect retains its own
renderer-owned pipeline and target-owned output; no effects share output channels.
The target shares cached BLAS/TLAS data across effects and views. Empty queues
are skipped, and frame cancellation releases every queue's recorded references.
This is a fixed pass sequence, not a resource-dependency render graph.

Inline Ray Query executes three independent fullscreen draws. DXR and Vulkan
fallbacks execute separate ray-generation entries against one output per dispatch;
Vulkan still splits large viewports into stripes to fit dispatch limits. Metal
fallbacks use separate compute entries. Backend encoders transition each output
for writing and subsequent composition; Slate loads existing scene color.

Shader stage entries remain in `StaticMesh.hlsl`. `RayScene.inc` owns shared
traversal/resources, `RayVisibility.inc` owns shadow/AO evaluation, and
`RayReflections.inc` owns reflection hit evaluation. Each reflected Lit hit still
traces its own single shadow ray, unless shadows are disabled, as part of the Reflection workload; it does not
reuse the camera-visible Shadow texture or evaluate hit-point AO. Reflection
sample counts and the single-bounce shading model are unchanged. Temporal
reflection filtering and secondary hit buffers remain future work.

### HDR scene color and tone mapping

Each window or offscreen target with a rendered view composes the sky, grid,
opaque lighting, reflections, toon material outlines and transparency in a linear RGBA16F
attachment. The pass can retain RGB above 1.0, including values blended by
either transparency path. The G-buffer still encodes material albedo in RGB8.

`RenderSettings.ToneMapping` defaults to Neutral with automatic exposure
starting at zero stops. Exposure scales scene RGB by two to the power of the
current exposure in stops. Neutral keeps exposed colors whose
largest channel is at or below 0.65 and uses a smooth shoulder above that,
scaling RGB together to preserve channel ratios. Clamp applies the same
exposure and clips each channel for comparison. Alpha passes through.
Window → Rendering Settings applies the tone mapper and Exposure mode to Scene
View and Game View for the current session. Manual controls step by 0.25 stops
from −8 to +8. Auto starts from the configured manual value
and moves toward an exposure that maps measured scene luminance to 0.18.
Bright-scene adaptation uses a rate of 3 per second, while dark-scene adaptation
uses 1 per second. The exponential step uses frame delta time, capped at 0.25
seconds to limit jumps after a stall. Static editor views set
`OverlayView::SnapExposure` to apply the metered target in a single redraw.
PIE and a playing Scene View preview retain temporal adaptation.

Auto meters a 16 × 16 grid of linear HDR pixels from each active view and
averages log luminance on the GPU to reduce the influence of highlights. Small
R32Float attachments hold the intermediate averages and temporal history.
History advances in the submitted graphics commands and is independent for
each view in a window. It survives surface resize and resets when a view stops
rendering or Manual is selected. Auto adds no per-frame CPU readback or queue
submission. GPU Profiler includes the automatic metering and adaptation passes
in Tone Mapping, separately from SMAA.

Window → Rendering Settings enables **Bloom** by default at intensity 0.3
and adjusts it from 0.0 to 2.0. Bloom extracts highlights with a soft threshold
based on the current exposure and filters them at half, quarter, eighth and
sixteenth resolution. Each view uses independent textures and clips the initial
samples to its bounds. The tone mapping draw adds the blurred scene-linear
light before applying exposure and resolving to SDR. Automatic metering reads
the original scene color before bloom and lens flare. The GPU profiler includes
bloom in **Tone Mapping**. Turning bloom off or setting intensity to zero skips
its filtering and sampling.

Window → Rendering Settings enables **Lens Flare** by default at intensity 1.0
and adjusts it from 0.0 to 2.0. RenderCore projects the Skybox sun independently
into each view. A small GPU pass samples opaque G-buffer depth around the sun
disk and stores one visibility-weighted color per view. Bilinear coverage
smooths partial occlusion, and the flare fades at the viewport edge and with the
setting sun. The tone mapping draw adds a halo and ghost shapes along the axis
from the sun to the view center. The flare is added after automatic metering and
scaled by the same exposure as the rest of the scene. Active flares are included
in the **Tone Mapping** GPU timing.

The resolve writes linear SDR to an sRGB attachment, which handles RGB
encoding. With SMAA disabled, it writes straight to the window or readback
target. Each view is resolved within its own bounds. Viewless regions keep the
frame clear color. Slate, including in-game HUD, and the editor's selection
outline compose afterward at their authored colors. Desktop swapchains and offscreen readback remain SDR
sRGB. HDR display output is separate from the scene's exposure.

### Spatial anti-aliasing

`RenderSettings.SmaaEnabled` enables SMAA 1x / High; it defaults to on
and is selectable as Off / SMAA 1x in Window → Rendering Settings. RenderCore's
`PostProcessRenderer` owns the official SMAA lookup data, pipelines and reusable SDR color,
edge and weight attachments. Resources are allocated on first use and replaced
transactionally when the output extent changes. Each Scene/Game viewport is
processed separately; lookup/search borders and neighborhood color samples do
not blend across view boundaries. Slate, including runtime HUD text, is drawn
after anti-aliasing and remains unaffected.

The RHI records an optional scene-color target and ordered postprocess texture
passes between scene composition and Slate. The last pass targets the original
window/offscreen color attachment; intermediate color attachments become
sampleable before the next pass. Pipelines retain immutable, contiguous texture
bindings with linear sampling; resize currently recreates those bindings and
pipelines together. Commands retain all inputs and outputs until submission or
cancellation. Off bypasses the SDR intermediate and all AA passes.
GPU Profiler reports the three-stage operation under
Anti-aliasing, separately from Scene composition and Slate. No additional per-frame
submit or CPU/GPU wait is introduced for AA.

The SMAA edge shader uses optimized compilation on macOS Debug as well: the
unoptimized Metal variant produced a GPU address fault in the edge encoder on
the validation device. The same inputs pass with that shader optimized, while
the other SMAA stages retain the normal configuration settings.

### Render settings and replaceable effect passes

Open **Window → Rendering Settings**. Shadow and AO offer disabled, raster,
8-ray full resolution, 16-ray half width/height with bilateral upscaling, and
16-ray full resolution. Shadow also offers Adaptive x16, the Windows D3D12
editor default. Other editors and standalone games default to 16-ray upscaled
shadows. AO defaults to 16-ray upscaling, and Reflection defaults to ray tracing
with disabled and SSR options available. Settings last for the editor session,
apply to Scene/Game View and detached views, and
do not write scene or project assets. Ray Shadow Radius sets the directional
light's angular radius for ray-traced shadows. It defaults to 0.5 degrees and can
be adjusted from 0 to 8 degrees in quarter-degree steps.

Transparency defaults to **Ray Traced**. Choose **Rasterized** to use the
sorted forward pass. When the device exposes neither inline queries nor ray
dispatch, the settings window shows **Rasterized (fallback)**. Scene View, Game
View and standalone rendering share the same selection and material contract.

`Engine` owns the owner-thread `RenderSettings` value and copies it into
`RenderFrameData`. The render worker never reads mutable editor state.
`StaticMeshRenderer` resolves a built-in implementation per output slot.
Internal `LightingEffectPass` implementations receive immutable geometry, views,
lighting and constants through `LightingEffectContext`, own pipeline resources,
declare whether they require the ray scene, and record their output. Replacing
an implementation does not change editor or platform code. Replacement passes
initialize before committing changes. Ray count/resolution changes reuse their
pipelines. Acceleration data is requested only when a selected pass needs it.

The factory is explicit. This is the seam for future pipeline authoring, not a
public Scriptable Render Pipeline API or resource-dependency graph. Current
contracts fix G-buffer, lighting effects, scene composition with transparency,
SMAA and Slate. Custom resource declarations, arbitrary
ordering, serialization and C# registration require a later public contract.

### Translucent surfaces

Apply **Engine Assets → Materials → Translucent**, or author a Material that
references `libe/Translucent`. Its linear `Tint` and `Opacity` parameters can
be edited on a game-owned Material. Custom shaders use the `TranslucentSurface`
domain and `Unlit` shading model. Their surface entry returns `float4` with
straight RGB and opacity. The ray and raster paths evaluate the same function.

The raster path sorts mesh bounds centers from back to front for each view.
Both paths read the opaque depth, composite into scene color, and run before
SMAA and Slate. The ray path includes translucent geometry in the shared
acceleration structure with a separate instance mask. Each camera ray traverses
up to 16 surfaces in closest-hit order within the visible segment. Surfaces
beyond that limit contribute no color, and coincident hits share an ambiguous
depth. A noninvertible translucent instance selects raster for that frame.
Translucent surfaces are excluded from shadow and ambient occlusion rays.
Secondary reflection and transmission use the same geometry as camera rays.
Lit translucency remains outside this contract.

#### Local vertex offsets

An Unlit `TranslucentSurface` Shader can set `"vertexOffsetEntry": "Offset"`
alongside its pixel `entry`. Define both functions in the same HLSL file.
For example, declare a Float property named `Phase` and animate it on the
Material to move the top edge of a subdivided mesh.

```hlsl
float3 Offset(float2 uv, MaterialParameters material)
{
    float bend = uv.y * sin(6.283185 * uv.x + material.Phase);
    return float3(0.0, 0.0, 0.08 * bend);
}
```

- The function receives vertex UV0 (zero when absent) and the captured material
  parameters for the pixel function. Return a finite displacement in mesh
  units. It is added after any skinning and before the local-to-world transform,
  so instance scale and rotation also apply to the displacement. Omitting
  `vertexOffsetEntry` keeps the shared vertex shader.
- Only existing vertices move. Supply sufficient subdivisions. UVs and mesh
  normals are preserved. Compute any change to the shading normal in the
  surface function. Keep scene texture lookups and screen derivatives in the
  pixel function. With `samplesOpaqueScene`, `SurfaceDepth` and `ScreenUv`
  describe the displaced triangles.
- Raster clipping and opaque occlusion use displaced positions. This path
  submits meshes even when their original bounds are outside the view.
  CPU bounds, picking, collision and the per-mesh transparency sort center
  remain unchanged. Intersecting transparent layers can sort incorrectly.
- Rebuild the target to compile the offset function for both the vertex stage
  and the GPU geometry pass. Ray Traced transparency evaluates the offset on
  the same submitted material values before building the camera ray scene.
  Each displaced submission has its own vertex output and BLAS, including
  instances sharing a mesh. The GPU geometry pass applies the current pose
  before the offset. The instance transform is applied by the ray scene.
  Hit depth and barycentric UVs come from the displaced triangles.
- A view-independent offset uses only its UV and material inputs. Legacy offsets
  reading the raster `Pass` view constants retain their raster shader.
  BuildTool reports the view dependency and the renderer uses the fallback
  when such a mesh is submitted.
- With matching geometry, pose and properties, the renderer reuses the
  displaced geometry. A pose or property change reruns the compute pass and
  updates the BLAS in place when the backend supports the existing geometry
  update path. Entries that change mesh or shader build new geometry.
- Each D3D12 target owns a ray surface buffer and a layout advanced at
  submission. The ordered direct queue transitions the shared table from shader
  reads to copy destination and back. Slots retain superseded allocations. Headers, overlays and decals occupy a contiguous prefix.
  The target retains one range per immutable normal or UV array and one per
  GPU normal stream, keyed by geometry. Reordering instances preserves offsets.
  New streams reuse gaps left by retired streams. Prefix growth beyond reserved
  space can displace overlapping streams. A moved GPU stream requires a full
  device copy before revision-based partial updates can resume. Identical
  scenes skip scene work. Changed scenes still rebuild the TLAS.
- New allocations reserve 25% extra rows (at least 256 when space permits),
  including prefix slack, within the 24-bit row limit. A fresh target, an empty
  ray scene followed by new instances, capacity growth or fragmented free
  space can require a full upload. An empty scene drops the cache. Other
  backends keep the dense table. Any future overlapping submissions must
  retain each layout with its buffer until its last reader finishes.
- Camera transparency keeps all world translucent layers together. When ray
  tracing or the compute stage is unavailable, a deformation pipeline cannot
  be created, or a translucent transform is singular, the entire world
  translucency pass uses sorted raster. The renderer logs `Translucency` with
  the active path and its reason. Previously compiled vertex-only assets
  use this fallback until rebuilt. Opaque ray effects retain their own
  settings and masks. `OpaqueSurface` and textured `SurfaceOverlay` Shaders
  reject `vertexOffsetEntry`.

#### Sampling the opaque scene

Set `"samplesOpaqueScene": true` on an Unlit `TranslucentSurface` Shader asset.
Rebuild the full target to update the compiled Shader and the embedded ray
catalog. This option is unavailable on `OpaqueSurface` and textured
`SurfaceOverlay` Shaders.

```hlsl
float4 EvaluateTransparency(SurfaceInput input, MaterialParameters material)
{
    const SceneSample base = SampleOpaqueScene(input, input.ScreenUv);
    const float gap = base.Valid ? max(0.0, base.Depth - input.SurfaceDepth) : 0.0;
    const float2 offset = input.WorldNormal.xy * 0.01 * saturate(gap);
    const SceneSample bent = SampleOpaqueScene(input, input.ScreenUv + offset);
    const float3 background = bent.Valid && bent.Depth > input.SurfaceDepth
        ? bent.Color : base.Color;
    return float4(background, 1.0);
}
```

- `ScreenUv` is the pixel center in the current viewport, with (0, 0) at
  its top left and positive Y down. Sampling selects the containing texel.
  Coordinates outside [0, 1) return black, `Valid = false` and `Depth = -1`.
- `SurfaceDepth` and valid `Depth` measure forward distance from the camera
  in world units for both orthographic and perspective views. A pixel with
  no opaque geometry still returns its background color but has invalid depth
  (-1). Reject displaced samples in front of the surface in the authored shader.
- `Color` is linear HDR RGB after sky, opaque lighting and surface overlays,
  before world translucency, exposure, tone mapping and UI. A shader opting in
  can return RGB above one. Alpha is clamped to [0, 1]. Return alpha one when
  output RGB already includes the background. This replaces any translucent
  layers behind this fragment. For ordinary straight-alpha blending, return
  the foreground color and its opacity instead.
- Raster and ray transparency share an immutable RGBA16F snapshot per target.
  With a requesting mesh in the frame the renderer resolves the opaque draws
  into that texture first, then copies it into scene color and blends the
  transparent layers. It reuses the allocation until the target size changes
  or the renderer shuts down. Without a requesting mesh it skips the extra
  render target pass and copy. When enabled, the SceneColor timing interval
  also includes any intervening camera ray transparency work.

#### Reflections on translucent surfaces

The same `"samplesOpaqueScene": true` opt-in exposes
`SceneReflection SampleSceneReflection(SurfaceInput input, float3 normalWS, float roughness)`.
Call it from an Unlit `TranslucentSurface` entry. Keep `reflectionEntry` for
opaque Lit reflectance. An entry can use either scene function independently.

```hlsl
float4 EvaluateTransparency(SurfaceInput input, MaterialParameters material)
{
    const SceneReflection hit = SampleSceneReflection(input, input.WorldNormal, 0.12);
    const float3 reflected = lerp(material.Tint.rgb, hit.Radiance, hit.Confidence);
    return float4(reflected, material.Tint.a);
}
```

Supply a world-space normal facing the viewer. The input may vary per pixel.
`Radiance` is the confidence-weighted mean of valid hits in scene-linear HDR,
before Fresnel, tint and surface opacity. `Confidence` ranges from zero to one.
Blend an authored environment toward `Radiance` by `Confidence`, then apply
the desired Fresnel and opacity. A miss returns zero for both fields.

Both orthographic and perspective views use the frame's Reflection setting.

- **Ray Traced** uses the shared acceleration structure for a path up to 40
  world units from the shaded point. Offscreen triangles participate. Opaque
  hits use the ray material catalog, interpolated UVs, base color atlas and
  direct lighting, including a shadow test when enabled. With ray-traced
  transparency active, translucent hits contribute color and coverage before
  the opaque hit. If the ray misses opaque geometry, the accumulated coverage
  is its confidence before roughness weighting. The caller provides the
  environment for the remaining weight.
- Camera ray transparency can use inline queries or dispatch. Sorted raster
  transparency, including displaced meshes, uses inline queries in its pixel
  shader. It needs 176 bytes of draw constants (the usual 128 plus light,
  radiance, camera position and shader ID). Vulkan checks this limit per device.
  When a receiver lacks this support, the device has no ray tracing, or the
  scene lacks traceable opaque geometry, the lookup falls back to SSR. The
  renderer logs `Translucent reflection` with the path or reason on changes.
- **SSR** walks opaque depth and samples the resolved snapshot, including
  overlays, with confidence fading at viewport edges. The traversal stops
  after 40 world units or 512 pixel boundaries. **None** skips reflection
  and returns zero confidence. Background sampling remains available.
- Roughness through 0.15 uses one direction. Higher values use three cone
  samples. Confidence fades from 0.40 to zero at 0.70. Avoid the call for
  materials that only need background color or depth.

#### Secondary translucent hits and transmission

With ray-traced transparency active, opaque and translucent ray reflections
can both hit translucent geometry. The renderer traces up to eight eligible
translucent layers in nearest-first order and stops at the first opaque hit.
Each layer returns straight scene-linear RGB and coverage in alpha. Opaque
geometry wins depth ties. Coincident translucent hits have ambiguous order.
After the limit, any remaining coverage comes from the opaque hit or the
environment. Shadow and ambient occlusion masks keep their existing behavior.

A shader that reads the opaque scene may specify
`"secondaryRayEntry": "ShadeSecondary"` on its `TranslucentSurface` asset.
The new entry evaluates local color only. It receives the hit's displaced
world position, the interpolated world-space mesh normal, UV0, and the
normalized world-space direction traveling into the surface. Compute any
wave-normal adjustment in the shader from the same frame's material values.

```hlsl
float4 ShadeSecondary(SecondarySurfaceInput hit, MaterialParameters material)
{
    return material.Tint;
}
```

A scene-sampling material without this entry is skipped by secondary rays.
Other world translucent shaders reuse their existing color entry with the hit
normal and UV0. Secondary evaluation cannot sample the camera snapshot or
launch more rays. The BLAS and captured properties are shared with the camera
ray pass. Both secondary ray origins follow the actual raster or RT receiver,
and ray-traced receivers ignore their source triangle when gathering layers.

For refraction, call `SampleSceneTransmission(input, normalWS, iorRatio)`
from a scene-sampling shader. Pass a world-space normal facing the incoming
ray and the ratio of the incident to transmitted indices of refraction.
`SceneTransmission.Valid` indicates that the camera ray pass traced a
transmission direction. `Radiance` includes the layers and their remaining
weight after shading an opaque hit or sampling the sky. `Distance` measures
world units from the receiver to the first opaque hit, with `-1` on a miss.
The ray travels straight through intermediate translucent layers. Each adds
color and coverage without bending or spawning more rays.

```hlsl
const SceneTransmission traced = SampleSceneTransmission(input, normalWS, 1.0 / 1.333);
const float3 background = traced.Valid ? traced.Radiance : SampleOpaqueScene(input, refractedUv).Color;
```

The call reports invalid outside the RT camera transparency path or when the
normal and index ratio yield no transmission direction. Keep the material's
screen-space fallback for those cases. Transmission works independently of the
Reflection setting. When the material includes transmitted background in its
primary color, return alpha one to avoid blending that background twice.

The atlas and snapshot use separate bindings (`t0` and `t8` on the ray
paths). BuildTool separates overlay entries from world transparency so
opaque reflections cannot read the snapshot before it exists. Rebuild the
whole target after changing a surface shader. The GPU profiler's Reflection
interval measures the opaque pass. Receiver work runs in Transparency for
camera rays or SceneColor for raster draws.

Use `SurfaceOverlay` for an unlit layer attached to an opaque surface, such as
an eye catchlight. Set `shadingModel` to `Unlit` and `samplesBaseColorTexture`
to `true`. The raster pass multiplies the surface entry's RGB and opacity by
the texture's RGB and alpha and depth-tests against opaque geometry. It blends
before world translucency in both rendering modes. Opaque ray reflections sample the
same straight-alpha textures and surface entries against the closest opaque
hit. The ray path groups layers with the same mesh, transform and skin pose,
blends each group in raster submission order, then composites up to 16 separate
overlay hits by depth. The overlay mask is visible only to reflection rays.

#### Water materials

Apply **Engine Assets → Materials → Water** to a flat, subdivided surface
mesh with UV0. For per-waterbody settings, create an editable Material in the
game's Assets and choose the built-in `libe/Water` Shader. The built-in Material
uses the same schema and defaults. A mesh regenerated during gameplay can keep
the material and the same UV mapping.

Use a horizontal XZ surface with +Y up, U increasing along +X and V along
+Z. A mesh may be translated or scaled along X and Z. Set `WaterUvScale` to
the corresponding **world lengths** spanned by one UV unit and keep the
actor's Y scale at one so wave heights match those units. Provide enough
subdivisions for the shortest enabled swell. The shader evaluates its water
coordinates as `(UV0 - WaterUvOrigin) * WaterUvScale`. Use a common origin
and mapping on adjacent meshes that should move together.

| Property | Meaning |
| --- | --- |
| `Swell1`, `Swell2`, `Swell3` | Amplitude, wavelength, heading in degrees from +X toward +Z, and signed speed in length units per second. Zero amplitude disables one wave. |
| `SwellDisplacementScale`, `RippleStrength` | Nonnegative multipliers. Set swell scale to zero for a flat surface and use the ripple multiplier to control shading. |
| `SuppressionMin`, `SuppressionMax`, `SuppressionFadeWidth` | A rectangle in water coordinates and the distance outside it over which swell strength returns to normal. Use a positive width and nonempty rectangle to enable suppression. Ripples continue inside. |
| `ShallowTint`, `DeepTint`, `ColorTransitionDepth` | Linear RGB scatter colors and the vertical depth at which water reaches the deep color. |
| `AbsorptionRgb` | RGB absorption coefficients in inverse world-length units. Transmission follows exponential decay with the path through the water. |
| `roughness`, `RefractionStrength` | Standard Material roughness and the multiplier for refractive offset or ray index contrast. Zero refraction uses the undistorted opaque snapshot. |
| `CausticsStrength`, `CausticsDepth` | Multiplier and maximum vertical depth for the projected light pattern. The scene directional light illuminates the pattern. |
| `FoamColor`, `FoamStrength`, `FoamWidth` | Linear RGB with alpha, a coverage multiplier in [0, 1], and the radius of a search on the water surface in world units. Strength changes coverage within the footprint. Zero strength or width turns off the effect. |
| `FoamMode` | `0` uses the original screen-depth search (default), `1` checks the height of the opaque surface, `2` traces contacts when a ray scene is available and otherwise uses mode `1`, and `3` disables foam. |
| `TimeScale`, `PhaseOffsetSeconds` | Playback rate and an additive offset in seconds. Set rate to zero to hold the specified phase for comparisons. |

The material uses the current directional light, sky and Reflection setting.
Raster and camera ray transparency use the same displaced surface. Rebuild
the full target and reopen the editor to update both shader paths. Existing
Water materials keep their property values.

With ray-traced transparency, positive `RefractionStrength` traces a ray from
the camera hit through the water even when Reflections is None. At strength
one, the ratio of refractive indices is 1 / 1.333. Strength scales the 0.333
contrast. The ray can reach objects outside the camera view and uses the ray
material catalog for lighting. Screen-only overlays are absent from that
lighting. Absorption uses the ray distance to the first opaque hit, or the
existing 50-unit deep-water approximation on a miss. A miss disables
caustics. The raster path and invalid transmission directions retain the
screen-space offset and opaque snapshot.

Reflections and transmission rays that encounter another Water surface see
its current displaced triangles. The local hit uses the swell slope and
approximates the water as a slab one `ColorTransitionDepth` thick. It converts
RGB absorption along that path into coverage using the luminance lost in
transmission, then blends from shallow to deep tint by that coverage.
The layer has no bottom-depth lookup, foam, caustics or recursive rays.
The remaining weight continues along the original ray.

The original contact foam search projects a world-space footprint into the
opaque depth snapshot, so a wide footprint can follow the projected silhouette
of overhanging geometry. Height-checked foam reconstructs positions from the
same snapshot and accepts surfaces close to the displaced water's local
tangent. Both screen-space modes depend on visible opaque depth.

Ray-traced contact foam finds nearby opaque geometry along the displaced water's
local tangent, using up to eight short rays per shaded water pixel. It shares
the geometry already available for ray-traced transparency or raster water
with inline ray-traced reflections. It excludes translucent geometry and
overlays. This is a local contact search, with coverage that depends on the ray
directions and surface curvature. Both new modes preserve the same color,
strength and width settings.

A calm lake Material at four world units per UV can use these values.

```yaml
version: 1
shader: "a21a54d8-64f2-41d6-8cba-56563143f394"
roughness: 0.18
properties:
  WaterUvScale: [4, 4]
  Swell1: [0.012, 2.8, 25, 0.4]
  Swell2: [0, 1, 0, 0]
  RippleStrength: 0.6
  DeepTint: [0.022, 0.11, 0.13, 1]
  FoamStrength: 0
```

A four-unit pool Material can use the same Shader.

```yaml
version: 1
shader: "a21a54d8-64f2-41d6-8cba-56563143f394"
roughness: 0.14
properties:
  WaterUvScale: [4, 4]
  SwellDisplacementScale: 0
  RippleStrength: 0.4
  AbsorptionRgb: [0.36, 0.20, 0.14]
  RefractionStrength: 0.55
  CausticsStrength: 0.2
  FoamStrength: 0
```

#### Opaque scene overlays

Use the `OpaqueSceneOverlay` domain for a mesh-bounded effect that reads
and recolors the lit opaque scene, such as an authored lighting correction.
Set `"shadingModel": "Unlit"` and `"samplesOpaqueScene": true`. Assign the
material to the mesh that bounds the effect and rebuild the full target.
An optional `vertexOffsetEntry` runs in the raster vertex shader for each
view. The surface entry uses standard scene sampling:

```hlsl
float4 CorrectLighting(SurfaceInput input, MaterialParameters material)
{
    const SceneSample scene = SampleOpaqueScene(input, input.ScreenUv);
    return scene.Valid ? float4(scene.Color * material.Tint.rgb, material.Tint.a) : 0.0;
}
```

- The overlay follows the same forward-depth test as raster translucency
  and writes straight-alpha HDR color. Use the sampled depth and viewport
  to restrict which opaque pixels the proxy affects. Depth stays unchanged.
- All opaque scene overlays in the view read the same pre-overlay snapshot,
  including any textured `SurfaceOverlay` draws. They blend in stable
  back-to-front mesh order. The renderer then captures the combined color
  for any world translucent material that samples the opaque scene.
- The overlay only contributes to the camera image and the composed opaque
  snapshot, which screen-space receivers can sample. Its proxy is excluded
  from ray geometry, and scene reflection sampling is disabled for the
  overlay shader. Its vertex offset leaves the world transparency path
  choice unchanged.
- One additional full-target RGBA16F attachment and copy are needed when
  both an opaque scene overlay and a scene-sampling world translucent
  material are present. Other frames use at most one snapshot.

Shadow Map uses a 2048-square depth map fitted to transformed cached mesh bounds,
shared across the target's views, receiver bias and 3×3 PCF. GPU Profiler's Shadow
interval includes map rasterization and visibility resolve. Cascades and camera
distance policies are not implemented. SSAO uses sixteen rotated spiral samples,
reconstructed world positions and a 0.75-unit radius; it affects ambient light
only. SSR walks at most 512 pixel boundaries with perspective-correct depth
intervals and tangent-plane intersection. Hits use G-buffer surface color with
direct/ambient lighting; misses and screen edges fall back to procedural sky.
It cannot reflect offscreen geometry or reuse hit-point Shadow/AO, and has no
temporal history. Ray reflection retains its existing quality and surface
evaluation. No Shadow also disables its secondary shadow ray.

Backends retain independent outputs. Pixel visibility uses RG16F and pixel
reflection RGBA16F; dispatch keeps the backend's required storage format.
Outputs are replaced after the previous submission completes when format/usage
changes. Neighboring slots can remain unchanged. Empty slots retain valid
bindings but composition never samples them. The existing offscreen workspace
case covers independent Shadow/AO output, SSR hits, mixed methods, quality
changes, UI selection and disabling previously active effects.

### GPU Profiler window

Open **Window → GPU Profiler** to enable per-pass GPU timestamps for the main
window. Its samples cover all views docked in that native surface. Detached
surfaces have independent devices/targets and are not aggregated into this view.
GBuffer, Shadow, AO, Reflection, scene composition and Slate each report the latest
completed interval in milliseconds. **Total GPU** measures the whole submission
from its first GPU work through final output/readback, independently of those
pass intervals. Resource uploads submitted separately before the frame's command
buffer are outside this interval. It includes acceleration-structure work and offscreen pixel
copies and GPU dependency stalls within the interval. CPU time and queue waiting
before the start timestamp are excluded. This is not time until the frame appears
on the display, and it is never computed by adding pass durations. Empty entries appear as `--`, distinct from
a measured zero. The UI explicitly reports unsupported timestamp hardware and
refreshes four times per second. Closing the tab disables query recording;
allocated query resources are retained for the next capture. CPU intervals appear
separately and do not contribute to Total GPU.
Pass intervals may overlap on pipelined GPUs; Total GPU reports elapsed GPU
submission time even in that case. The target currently submits to one graphics
queue. Future independent queues must join before the total end marker rather
than adding their durations.
Reflected-hit shadow work remains part of Reflection's interval.

`RhiGpuProfiler` publishes fixed-size snapshots under a short CPU mutex, while an
atomic flag controls recording. No reader waits on GPU work. Renderers attach this
native telemetry object to `RhiFramePasses`; the owner thread never reads a backend
query pool or mutable render-target state directly. Cancellation clears the frame's
reference without publishing unsubmitted work.

- D3D12 writes timestamp queries around each pass, resolves only executed pairs
  into a reusable readback buffer, and converts ticks with the graphics queue's
  timestamp frequency after the target's existing submission fence. A separate
  pair brackets acceleration-structure work, rendering and final output copies.
  Additional D3D12 intervals cover vertex deformation (skinning and material
  offsets together), BLAS builds or updates, TLAS builds and ray surface copies.
  A reused scene skips these ray intervals. Deformation can also run for raster.
  The matching render-thread values in `RhiGpuTimings::CpuMilliseconds` use
  `CpuPassIndex(RhiCpuPass::Encode)` and the other CPU pass indices. Encode
  starts at target preparation and ends at command-list close. It includes
  ray table construction and upload (allocation, mapped writes and GPU copy
  recording). `RaySurfaceUploadBytes` counts CPU-written table bytes, excluding
  GPU-generated normals and the separate material property buffer.
  `RaySurfaceStaticUploadBytes` is the immutable subset. On each table update,
  `RaySurfaceCapacityRows` reports allocated float4 rows and `SurfaceRebuild`
  reports NotRequired, Initial, Capacity or Fragmentation. Count full rebuilds by
  reason. Frames that skip table work report zero bytes and zero capacity. Submit
  measures ExecuteCommandLists. Present covers the window call only. Fence
  wait measures backpressure on the slot or submission limit, a resize drain,
  or synchronous readback. A window sample reports the wait to prepare or
  submit that frame, even when the waited fence belongs to an older frame.
  CPU image unpacking after the fence is outside these intervals. Other
  backends leave these additional timing slots empty.
- Vulkan checks the selected queue family's timestamp valid bits and the physical
  device's timestamp period, handles counter wrap, and reads results without
  `VK_QUERY_RESULT_WAIT_BIT`. Window results are published at the next existing
  frame-fence wait; offscreen results follow the existing readback fence. Only
  submitted command buffers can publish samples. Total uses a submission-start
  top-of-pipe timestamp and a final bottom-of-pipe timestamp.
- Metal uses the timestamp counter set when stage-boundary sampling is supported.
  Render passes sample vertex start through fragment end; compute passes sample
  encoder start/end. Counter resolution follows existing command-buffer completion.
  Unsupported counter sets or sampling points produce an unsupported per-pass
  snapshot. Total uses the completed command buffer's GPUStartTime/GPUEndTime and
  remains available independently of stage-counter support.

Profiling adds query and readback work but no additional GPU fence wait, queue-idle
wait or timing-specific pipeline barrier. ReadPixels remains synchronous. The offscreen editor reflection probe verifies finite results
for executed passes, missing entries for skipped ray work and profiling-window
capture enable/disable, reusing its normal rendering frames.

References: [D3D12 timing](https://learn.microsoft.com/en-us/windows/win32/direct3d12/timing),
[Vulkan timestamp queries](https://docs.vulkan.org/spec/latest/chapters/queries.html#queries-timestamps),
[Metal counter sampling](https://developer.apple.com/documentation/metal/sampling-gpu-data-into-counter-sample-buffers).

#### Correlating CPU preparation with a D3D12 submission

Use one profiler per target. In a synchronous capture the caller can join its own
tick number to the newly published sample immediately after rendering.

```cpp
const auto profiler = renderer.GetGpuProfiler();
profiler->SetEnabled(true); // Once at the start of the capture.
const auto previous = profiler->Read().SampleNumber;
auto pixels = renderer.RenderOffscreen(frame);
const auto sample = profiler->Read();
if (sample.SampleNumber != previous && sample.Preparation && sample.PixelReadback)
{
    const auto id = sample.FrameId;
    const auto& prep = *sample.Preparation;
    // Log the application tick with id, prep.RecordFrameMs, prep.MeshMisses,
    // sample.PixelReadback->TotalMs and sample.CpuMilliseconds.
}
```

`FrameId` is the target's submission number. Do not equate it with a simulation
tick. A window publishes asynchronously and Read returns only the latest completed
sample. A poll can miss submissions. Use the timeline markers for correlation.
Preparation runs on the recording thread (the desktop render worker or the
synchronous caller). Measurements are elapsed milliseconds, including scheduling
and driver time. Missing optionals indicate unsupported or skipped work. A
measured zero is valid. Counts and byte totals are per recording, including all
views. Vulkan and Metal leave these additional fields empty.

- `Preparation.RecordFrameMs` covers WindowRenderer recording. It contains
  `CacheCleanupMs` (expired mesh, surface and texture entries), `MeshRecordMs`
  (StaticMeshRenderer recording), and other work including postprocessing and Slate.
  Hits and misses count geometry lookups, possibly multiple per instance.
  Evictions count expired geometry entries.
- `MeshMissMs` includes bounds, UVs and triangle or corner expansion
  (`VertexExpansionMs`), base pipeline creation and insertion. `VertexUpdateMs`
  covers changed page selection and packing of full or partial dynamic updates.
  `DrawCommandsMs` covers command recording after instance preparation, including
  view culling, lighting, decals and transparency. These scopes can nest.
- `PipelineCreateMs` accumulates RhiPipeline initialization across the whole
  recording. It includes graphics and deformation compute PSO calls and geometry
  buffer creation. `BuffersCreated` and `BufferBytes` count vertex and skinning
  resources at their requested widths, including associated normal/link storage.
  `PipelineReleaseMs` covers pipeline state destruction during recording, including
  BufferReleaseMs for geometry buffer references. BufferReferencesReleased
  counts references, so shared resources can outlive a release.
  `RayColorAtlasMs` covers appending rows or rebuilding the ray color atlas,
  including the synchronous upload. `RayColorAtlasBytes` counts only the
  uploaded atlas rows including padding and any newly allocated spare rows.
  A fully resident set skips this work (zero bytes and no atlas interval).
  The raster decal texture is a separate upload on first use.
  `TextureUploadMs` includes the synchronous fence wait (`UploadWaitMs`).
  D3D12 waits for completion directly and polls only if wait registration fails.
  Texture bytes count source pixels. Driver-internal waits are charged to their
  enclosing calls. These counters exclude allocations during backend encoding.
- RayCacheReplaceMs covers replacing the ray scene after ExecuteCommandLists,
  which can release old geometry still referenced after cache cleanup.
  `SlotReleaseMs` measures dropping the submission's retained references after
  its fence. For windows that work runs during a later retirement pass and can
  overlap another sample's CPU intervals. `PixelReadback` applies only to
  offscreen targets. Its TotalMs includes output allocation, mapping, CopyMs
  (row copies) and unmapping. Bytes counts tightly packed RGBA8. The GPU copy
  and CPU fence wait precede this interval.

For synchronous offscreen captures subtract RecordFrameMs, Encode, Submit,
FenceWait, RayCacheReplaceMs (when present), SlotReleaseMs and pixel TotalMs once each from wall time. Remaining
time includes frame setup and clearing, clock calibration, query publication and
unscoped submission bookkeeping. Do not subtract nested intervals or GPU time.
Disabled captures retain fixed-size storage, flag and thread-local pointer checks.
The preparation and pixel timers take no clock readings or heap allocations when
disabled. No extra GPU synchronization is required.

### Shadow quality

The upscaled pass traces 16 rays per shaded sample at half width and half height.
Shadow visibility is reconstructed against full-resolution depth and normals. If strict
interpolation rejects every sample, a wider geometry-ranked search supplies a
fallback instead of assuming full illumination. This reconstruction work belongs
to the scene composition GPU interval.

`RenderSettings.Shadows` selects the implementation and quality preset. The pass
resolver derives private ray-count and resolution values from the captured
settings; directional-light data contains only the light direction and radiance.
The settings window offers 8-ray full, 16-ray upscaled, 16-ray full and
Adaptive x16 tracing. Adaptive starts with the existing half-resolution pattern.
A full-resolution classification pass checks a neighborhood of coarse samples for
visibility changes or missing samples, and traces 16 rays at the selected receivers.
On uniformly lit or occluded neighborhoods, one center ray can detect a missed
thin shadow or gap. The center ray only decides whether to refine. When a selected
receiver coincides with the full-resolution pixel that seeded its coarse texel,
that texel already contains the same sixteen-ray sample.

The deferred bilateral filter accumulates the weight of taps that still need
coarse shadow visibility. It reconstructs that contribution only when the weight
is nonzero or the center pixel uses the coarse result. Fully covered filter
footprints therefore resolve with the full-resolution samples alone. Both filters
reuse the center tangent plane expressed in pixel and depth offsets to evaluate
neighbor distances. AO and reflections keep their own settings.

Adaptive refinement uses D3D12 inline ray queries. Other ray paths use 16-ray
upscaling for this preset, and devices without ray tracing use the shadow map.
The GPU Profiler reports the half pass as Shadow and classification and retracing
as Shadow refinement. Reconstruction and filtering are included in scene composition.
Settings persistence is not implemented.

### Ambient occlusion

The default is sixteen rays at half width and half height.
`RenderSettings.AmbientOcclusion` independently selects disabled, SSAO, 8-ray full,
16-ray upscaled or 16-ray full visibility. Disabling AO skips its pass and makes
ambient visibility neutral during composition.

Half-resolution AO reuses Shadow's full-depth/normal reconstruction and rejected
sample fallback. Geometry reads are shared, but the spatial tent radii differ:
Shadow uses 1.5 low-resolution texels, while AO uses 2.5. This lets AO average up to
5 x 5 nonzero samples on a common surface, compared with the previous 3 x 3,
without widening Shadow's filter. The same normal-agreement and tangent-plane
rejection protect surface boundaries; no extra rays or temporal history are used.
A wider screen-space filter can soften very small contact features and does not
remove all sampling noise. Its cost belongs to scene composition, so compare Total
GPU as well as AO time. The target textures retain their full-size allocation.

Sixteen rays at half resolution trace half as many rays as the original eight-ray
full-resolution setting, before reconstruction cost. The original eight-direction
pattern remains available; sixteen rays use a stratified cosine hemisphere.

The AO pass reuses the G-buffer's reconstructed world position and normal and the same acceleration structure as directional shadows. By default, it fires sixteen cosine-weighted rays over the normal's hemisphere. Each ray stops at its first opaque triangle or at one world unit. The blocked fraction scales the ambient term by up to 80%. Direct diffuse lighting still uses its own shadow visibility.

Ray-traced ambient occlusion also works without a Directional Light.

Each pixel independently rotates the disk and hemisphere sample patterns. Distinct stable hashes for shadows and AO avoid coherent sample silhouettes without changing the ray counts. Shadow and AO each write their factor to a separate RG16Float target on the inline path; dispatch targets use backend-supported RGBA float formats. For full-resolution settings, Deferred Lighting resolves them with a 5 × 5 spatial filter; half-resolution settings use the reconstruction described above. It rejects taps outside the current view and on the background, and downweights neighboring pixels with different normals or depth displaced from the center tangent plane. This lets the filter follow a sloping surface while preserving mesh boundaries. Sampling uses no temporal history.

For the HLSL migration, the legacy MSL and translated shaders produced identical
RG16Float visibility buffers and 42 final frames on an M2 Pro Mac mini. Measurements
used the Development offscreen editor probe at 1281 × 756 with a Box over a Plane.
Each binary ran three times in alternating order with 30 warm-up frames per workload
and at least 294 valid samples per variant. Metal fragment-stage timestamps measured
a median visibility pass of 1.017 ms before and 0.973 ms after for shadows plus AO.
AO alone measured 0.389 ms before and 0.379 ms after. The offscreen command buffer
including color readback measured 1.643 to 1.596 ms for shadows plus AO and
1.010 to 0.999 ms for AO alone. These timings apply to the measured scene and GPU.

## User surface shaders and materials

The engine ships `libe/Lit` and `libe/Unlit` Shader assets and matching white
Materials with a `Tint` property. A game's Project panel lists them under
**Engine Assets → Materials**, alongside **Polished Metal**, a reflective Material
using the built-in Lit Shader. Apply a Material by dragging it onto a mesh, or
reference the built-in Shader GUID from a game-owned Material.

Both use the opaque surface and depth passes. Lit receives the scene's diffuse
lighting, shadows and ambient occlusion. The lighting pass resolves Unlit
directly from its base color and skips per-pixel shadow and AO ray queries on
its surface. Its mesh can still occlude light and cast shadows on Lit meshes.

An opaque static mesh component may reference a Material asset by GUID. The Material
references a Shader GUID and stores named overrides. Meshes and shaders are shared
across materials. The current scene format accepts an optional `material` alongside
`mesh` in StaticMesh settings. Play In Editor preserves the references, and a
component without a Material keeps the built-in surface appearance.

Place a `*.shader.libeasset` descriptor and its HLSL source under the project's
`Assets/` tree. Use JSON for the descriptor and its `.meta` file. Editor builds
automatically stage the descriptor, metadata and HLSL source for engine shaders
under `Assets/BuiltIn/Shaders/` beside the executable's other assets. The
metadata uses the asset registry's usual version, GUID and type fields, for example
`{"version":1,"guid":"ef95cd40-4827-4931-ad26-bcb47c1a4a64","type":"Shader"}`.

```json
{
    "version": 1,
    "name": "Example/Lit",
    "domain": "OpaqueSurface",
    "shadingModel": "Lit",
    "source": "Lit.hlsl",
    "entry": "EvaluateSurface",
    "properties": {
        "Tint": { "type": "Color", "default": [1, 1, 1, 1] }
    }
}
```

The optional `shadingModel` field defaults to `Lit` and also accepts `Unlit`, `Toon`
and `ToonFace`. The `libe.ToonRendering` Runtime module owns the shared cel lighting,
toon G-buffer encoding, projected outlines and hair-shadow sampling.
Add `"libe.ToonRendering"` to a game module's `PrivateDependencies` to enable
the feature in every target that includes that module. A single target can
also select it under `additionalModules`. BuildTool uses the resulting module
graph to select the native and HLSL variants and stage the four built-in Toon
Shader descriptors with their existing GUIDs. Targets outside that graph skip
Toon and ToonFace Shader assets. A packaged scene that uses one of those shaders
needs the module in its player target as well as its editor target.
Authored module shaders can reuse cel lighting with `#include "Toon/Lighting.inc"`.
Apply a Toon Material to the mesh to use that lighting.

The built-in `libe/Textured Toon` Shader uses the same Tint and base-color texture
as `libe/Textured Lit`. The deferred pass shades Toon surfaces with three color
bands and a view-dependent rim. Toon surfaces use the
shared shadow and ambient occlusion results and can appear in other surfaces'
reflections. Their own lighting uses the toon ramp in place of PBR reflections.
A Toon descriptor can set `toonShadowStrengthProperty` to the name of a declared
Float property. The built-in `libe/Textured Toon` uses `ShadowStrength`.
Negative values preserve the original ramp. Values from 0 to 1 separate form
shading from cast shadows. A fully occluded bright surface can reach the middle
tone at strength 1, while surfaces already at or darker than that tone retain
their form shading. Ambient occlusion still applies independently. The material
setting also applies to ray-reflection hits and does not change shadow casting.
The optional Toon descriptor field `toonLightFeather` ranges from 0 to 1.
It widens the bright-to-middle transition equally on both sides of its original
threshold. The middle-to-dark transition retains its original width. The
built-in `libe/Textured Toon Cloth` uses 0.4 and exposes the same material
properties as `libe/Textured Toon`.
BuildTool generates `MaterialParameters` from the descriptor. Author the
surface function in the adjacent `Lit.hlsl` file. RGB values are linear and
the opaque pass packs base color, world normal and reflectance into the G-buffer.

```hlsl
SurfaceOutput EvaluateSurface(SurfaceInput input, MaterialParameters material)
{
    const SurfaceOutput surface =
    {
        material.Tint.rgb,
        input.WorldNormal,
    };
    return surface;
}
```

`SurfaceInput.Uv` is the interpolated mesh UV0 (`float2`, bottom-left origin).
Opaque, translucent and overlay entries and the optional Lit reflectance
function receive the same coordinates in rasterization and at ray hits.
The renderer leaves the values unclamped and unflipped, including on meshes
without a base-color texture. Missing UV0 yields `float2(0.0, 0.0)`.
Only the built-in image sampling step converts V to `1.0 - V`.

For example, a `TranslucentSurface` entry can display UV0 as a gradient
with a `Float` property named `Opacity`.

```hlsl
float4 EvaluateTransparency(SurfaceInput input, MaterialParameters material)
{
    return float4(input.Uv, 0.0, material.Opacity);
}
```

Create a `.libeasset` with metadata type `Material` and a unique GUID. Omitted
properties take their Shader defaults. Drag the Material from the Project
panel onto a mesh in Scene View, then save the scene to persist the assignment.
The Static Mesh section in Properties shows the assigned Material.

```yaml
version: 1
shader: "ef95cd40-4827-4931-ad26-bcb47c1a4a64"
roughness: 0.18
metallic: 0.75
properties:
  Tint: [0.88, 0.055, 0.36, 1]
```

For base-color textures, use the built-in `libe/Textured Lit` Shader (GUID
`08c58d0b-da7e-485c-9975-4c028f723940`), or set `samplesBaseColorTexture` to
`true` in a custom Shader descriptor. Add `baseColorTexture: "<GUID>"` to the
Material. The referenced `ColorTexture` asset stores PNG, JPEG or TGA bytes
in its `.libeasset` payload, with the standard metadata sidecar. Packaging
follows the Material's texture GUID and preserves the encoded image. An
opted-in Shader without a texture uses white.

The opaque pixel shader samples linear-filtered sRGB color at the mesh's UV0
(bottom-left origin) and multiplies the evaluated base color. Static, bind-pose
and GPU-skinned meshes use the same UV convention. The renderer shares the GPU
upload while the texture is in use. Rasterization and ray-reflection hits use
one mip with clamp addressing and ignore texture alpha for opaque surfaces.
Ray hits interpolate the same UV0 on static and skinned triangles and filter
decoded sRGB texels in linear light. The renderer retains the packed reflection
texture across frames with the same source images. If their combined pixels
exceed a single device-sized texture, opaque hits with excess images use the
authored color and the affected overlay layers leave the reflection uncovered.

Lit Materials accept `roughness` and `metallic` in [0,1], defaulting to 1 and 0.
An optional Lit Shader descriptor `reflectionEntry` names an HLSL function
taking `(SurfaceInput, MaterialParameters, float2 defaults)` and returning
`float2(roughness, metallic)`. The function can vary reflectance per pixel.
The compiled Shader format includes the shading model for offscreen ray hits.
Rebuild the target to regenerate older compiled Shader artifacts.

`libe/Textured Toon Face` uses the opaque `ToonFace` shading model. Supply a smooth
normal field in the face mesh (for example, normals transferred from a proxy).
For a skinned mesh these normals animate with the vertices. The face uses one
soft shadow band driven by that normal field and directional light. Face
geometry still occludes other surfaces. The ordinary `Toon` shading model
retains its stepped lighting.

For hair, use `libe/Textured Toon Hair` or set `castsFaceShadow: true` in an
opaque surface Shader descriptor. Attach the hair and `ToonFace` meshes to the
same Actor. The render snapshot assigns these surfaces a frame-local group.
Directional ray shadows reuse the skinned hair geometry in the scene
acceleration structure. An instance mask narrows traversal to tagged casters,
and the ray only accepts hits with the receiver's group. The second shadow
visibility channel stores these results, and its filter keeps groups separate
across face boundaries. The short ray cone follows the directional light on
front-lit skin and blends toward an above-face fill direction derived from the
smooth face normals at grazing and backlit angles. The resulting soft hair tint
also blends over the shaded side of the face, at reduced strength. With raster
shadows or shadows disabled, the face uses its normal-driven band alone.

**Window → Rendering Settings → Toon Outline** applies to both Scene and Game
View. Off draws no line. Legacy darkens the inside edge of the original silhouette.
G-buffer is the default and blends a configurable sRGB ink color onto the foreground
side of visible outlines. It detects depth discontinuities, including where one
Toon surface occludes another. A depth test that discounts the local slope avoids
outlining ordinary changes in shading normals. ToonFace draws the jawline over
recessed neck and clothing surfaces. Toon materials marked `castsFaceShadow`
use a lower depth threshold where they cover ToonFace, so bangs draw a line over
the forehead. The larger threshold for other surfaces keeps shallow eye seams clean.
Eyelens overlays do not write into the G-buffer and are
composited after the outline. The editor exposes color presets and widths from
0.5 to 4 render pixels in half-pixel steps. Fixed Width uses the chosen width
at every distance. Scale by Screen Size is the default and treats the width as
a maximum. It projects the combined opaque bind-space bounds of the Actor's
meshes per view, without clamping to the viewport or using the visible pixel area.
The longest projected dimension reaches the full width at 180 render pixels.
Below 54 pixels the width stays at 0.5 pixels and opacity fades to zero at 18 pixels.
The session settings are shared by all views and do not require ray tracing.

The deferred lighting pass traces a single-bounce closest-hit reflection
against the scene geometry, including meshes outside the view. Glossy SSR and
ray-traced reflections use three disk samples stratified in radius and rotated
per pixel. Composition smooths the result with a 5×5 filter guided by the
receiver's plane, normal and material. Smooth surfaces keep a single sharp
reflection, and rough surfaces fade toward an approximate sky reflection.

Rasterization and ray hits execute the same authored `EvaluateSurface` function.
Both receive a normalized, interpolated world normal, UV0 and the same Material
parameter layout. The ray surface table carries the compiled Shader ID and
actual Material values. BuildTool includes each discovered Shader function in
the target's ray shader catalog, with namespaces isolating shader declarations.
The optional reflectance function also executes at the ray hit. Surface output
color and reflectance use the same normalized ranges as the G-buffer, whose
packing introduces quantization. Ray hits evaluate surfaces independently of
camera-visible G-buffer values. The legacy `reflectionTint` Material field is
accepted for existing files and does not replace evaluated surface color.
An Unlit hit returns its evaluated color directly. A Lit hit receives ambient
and directional lighting with a shadow ray. Toon hits use the matching toon or
face lighting with the reflected viewing direction. Lighting remains a single
bounce. Reflections include surface overlays on visible hits. Editor overlays
and UI are drawn on the camera image.

A full target build discovers Shader assets in the game and engine asset trees.
To share an engine-owned Shader across games, stage its descriptor and metadata
with the module's existing runtime asset rules so the game registry can resolve it.
It compiles the generated `GBufferPixel` entry using the existing desktop
shader toolchains and stores the property schema and binary together under
`Shaders/` beside the executable. DebugGame compiles game-owned Shaders as
Debug and engine-owned Shaders as Development. The cache tracks the descriptor, source,
includes, template and tool identities. Material values edited through Properties
update live. [Refresh](AssetEditing.md#refresh) reloads rebuilt Shader assets.
Windows editors with a native game DLL incrementally compile surface pixel
and optional vertex shaders during Refresh. Both stages share a cache entry
and are published together after successful compilation. The ray shader code
is embedded in the executable.
Rebuild the target and reopen the editor to update that code or change the
ray shader catalog. A changed catalog blocks the independent build to keep
surface IDs and layouts consistent. Other editor targets require a target
build to compile shader sources. Each compiled artifact is replaced only
after compilation succeeds.

Edit Tint and other overrides in Properties or the Material file; see [asset editing](AssetEditing.md).
Surface Shaders declare named `Float`, `Float2`, `Float3`, `Float4`, and linear
`Color` properties. The descriptor provides defaults, and a Material YAML file
overrides values by name. BuildTool emits one `float4` row per declared property
and generates the same typed accessors for raster, deformation compute and ray hit
shaders. `MaterialParameters.Reflectance` exposes the Material's roughness and
metallic in that order. The frame captures values after preview time evaluation
and binds one read-only buffer. Draw constants, deformation jobs and ray surface
headers identify each material block by its first row. Draws using the same mesh
and Shader reuse the pipeline and GPU vertex buffer across Materials. Camera RT
transparency refits geometry with its local vertex offsets before tracing hits.

Declare `vertexOffsetProperties` in the Shader descriptor to list the parameters
used by its offset entry. Its signature then takes `VertexOffsetParameters` in
place of `MaterialParameters`. The entry reads the listed fields from the same
frame buffer. The RT deformation cache compares those inputs, the mesh and the
pose, so editing a shading-only field can reuse the displaced vertices and BLAS.
Existing offset entries keep their original signature and compare the full block.

Rebuild the full target to regenerate the Shader bytecode and ray catalog for this
binding. Packaging writes variable-length `LMT4` Material payloads. The runtime
also reads `LMT2` and `LMT3` Material values when their Shader schema matches.

### Scene View animation preview

Turn on **Animation Preview** in the upper right of Scene View to play
shader animation while editing. Turn it off to pause at the current frame.
The clock starts at zero and advances only while Scene View is visible
outside Play. Views rendered together share the same captured materials
and ray scene.

Bind a Shader's existing `Float` property to the preview clock by adding
`"animationPreviewTimeProperty": "Phase"` to its descriptor, where `Phase`
is the property name. Rebuild the target and reopen the editor. Preview
seconds add to the authored value in the captured frame. Raster shading,
ray hits, and vertex deformation all read the same result. The editor scene
and its materials retain their authored values. This legacy binding adds time
during Scene View preview. During Play, the same property retains its
ordinary material value.

For an authored Shader that should run on both clocks, declare
`"sceneTime": { "property": "PhaseOffsetSeconds", "scaleProperty": "TimeScale" }`.
Both names refer to distinct Float properties. Omit `scaleProperty` to use
a scale of one. Keep those fields separate from a legacy preview binding.
The captured value of `property` is the authored offset plus the selected
clock's seconds multiplied by the authored scale. A shader sees the captured
time when it reads the property. Editing or saving the Material still uses
the original offset and scale. Include the time property in
`vertexOffsetProperties` when displacement reads it.

The Play clock starts with each `Scene::BeginPlay`, advances with that scene's
simulation ticks even in the absence of ticking Actors, and clears on
`Scene::EndPlay`. Rendering the same scene state again holds the phase.
The Scene View preview clock controls the edit render and holds its last
value when preview is toggled off. The frame shares the evaluated material
block between raster, RT shading and geometry deformation.

## Image decoding and texture upload

`Image::Load` reads a filesystem path and `Image::Decode` accepts encoded bytes. Both enforce a 64 MiB encoded-input limit. The pinned stb_image decoder limits PNG, JPEG and TGA to 16384 pixels per axis and 33,554,432 pixels total before allocating pixel buffers. Its local PNG changes reject invalid palette indices and bound decompression by the expected scanline bytes, including Adam7 passes. Successful decoding produces tightly packed, top-to-bottom RGBA8 with straight alpha. Unsupported formats and rejected inputs fail with an exception. Color profiles, EXIF orientation, HDR, mipmaps and color-space conversion are not handled. JPEG has opaque alpha. `LoadTexture` in RenderCore connects file decoding to `RhiTexture::Initialize`, which also accepts caller-supplied RGBA8 pixels. The decoded-image texture assumes sRGB and uses a single RGBA8 SRGB mip (RGB is decoded to linear on sampling; alpha is unchanged), and retains its device state independently of the `RhiDevice` wrapper. The upload synchronously waits for GPU completion and consumes its input before returning. D3D12 uses an aligned staging buffer, copy and transition; Vulkan uses a coherent staging buffer, transfer and image barriers. These operations use the device's graphics queue and follow the existing main-thread device contract.

`RhiTexture::Update` accepts a nonempty, in-bounds pixel rectangle with tightly packed rows in the texture's creation format. It synchronously stages and copies only that region, preserving the rest of the texture and its descriptors. D3D12 aligns staging rows and transitions shader-resource -> copy-destination -> shader-resource; Vulkan transitions shader-read -> transfer-destination -> shader-read on the same graphics queue. Bounds checks avoid unsigned overflow and reject incorrect payload lengths. These main-thread operations complete before returning. Recorded draw commands hold a texture reference, not a pixel snapshot: an update before `Present` is visible to those commands. Resource dimensions remain fixed. General asynchronous upload scheduling remains future work.

RhiTexture also supports single-mip RGBA32Float numeric data (16 bytes per texel); initialization/update validate byte lengths against the selected format. This enables the direct outline glyph cache without converting coordinates into normalized image channels. Image loading uses Rgba8Srgb; direct RhiTexture uploads default to linear Rgba8Unorm. See [Font.md](Font.md) for the cached Bezier/band data, shader coverage and current quality limits. The glyph pipeline reuses generic sampled-texture bindings but uses integer Load operations and directly blends coverage into the current window target; it creates no glyph bitmap or SDF atlas.

RhiDrawCommand optionally retains one texture; SamplesTexture pipelines require it and reject missing bindings or textures from another device. D3D12 binds a shader-visible SRV heap and static point/clamp sampler; Vulkan binds sampled-image and sampler descriptors. Both retain textures through command execution (Vulkan texture destruction waits for the device). SlateRhiRenderer owns the image shader and independently composes textured and solid rectangles in submission order. ImageWidget in Slate emits a fixed-size image rectangle; viewport clipping also clips UVs instead of stretching the surviving area. Null rendering performs the same CPU preparation. The editor displays a 2x2 RGBA diagnostic image enlarged to 96x96, checked at four texel centers by the GUI smoke test. Filtering is currently nearest/clamp with a single mip. Image textures decode sRGB RGB before modulation/blending; linear UNORM and float-data textures remain explicit alternatives. General sampler settings, asynchronous streaming and GPU readback remain future work.

Initialize creates a device and one graphics queue, rejects double initialization, and commits state only after success. Local RAII state releases partial initialization on exceptions. Shutdown is idempotent, and a device can be initialized again afterward. GetInfo requires an initialized device and reports the API, UTF-8 adapter name, software-device flag and fragment ray query support. Initialization, shutdown and access are main-thread operations. These infrastructure objects use native RAII.

Engine opens its window, obtains a borrowed WindowSurface through PlatformApplication, then initializes RenderContext with the window surface. SlateRhiRenderer creates and owns its pipelines on the device. WindowSurface contains a window-system tag, opaque native handles and the current drawable extent; no Win32/Xlib header is exposed in RHI contracts. Zero extent suspends presentation. Initialization failure releases the swapchain/device and closes the window. Explicit shutdown and reverse member destruction release swapchain GPU resources before the device, surface and window.

Headless RhiDevice.Initialize remains available for lifecycle tests and tools. A headless or uninitialized device cannot create a presentation swapchain. Window-backed Vulkan initialization enables surface/swapchain extensions and selects a graphics queue that can also present to that surface; separate graphics/present queue families are not implemented in this bootstrap.

## Backends and requirements

Android uses VulkanRhi with `VK_KHR_surface`, [`VK_KHR_android_surface`](https://docs.vulkan.org/refpages/latest/refpages/source/VK_KHR_android_surface.html)
and `VK_KHR_swapchain`. It borrows the activity's native window through
`WindowSystem::Android` and shares device selection, sRGB attachment selection,
frame synchronization and presentation with Linux. The loader and device must
support Vulkan 1.1. Commands newer than the Android API 26 Vulkan exports are
resolved at run time. [MobileSmokeApp](NativeBuild.md#android-development-apk)
draws a rotating cube on the activity thread. The renderer uploads 36 vertices
with face colors and normals once per device. The [shared shader](../Samples/MobileSmoke/Assets/Shaders/Cube.hlsl)
applies perspective projection, shades each face and draws an RGB triangle in
face-local coordinates. Depth testing and writes hide the rear faces without
sorting. The iOS app uses the same shader and draw call with Metal. Scene
rendering and recovery from device loss remain outside this path.

The Android viewport and shader use the current window orientation. When
supported, the swapchain requests the identity transform so the compositor
handles panel rotation. Claiming pre-rotated content would stretch the triangle
in landscape. A deliberate transform mismatch can keep the surface suboptimal.
In this case VulkanRhi still recreates on resize or out-of-date results.

MetalRhi links the macOS Metal, Cocoa and QuartzCore frameworks. It creates the system-default hardware MTLDevice and one MTLCommandQueue, reporting GraphicsApi::Metal, the UTF-8 device name and IsSoftwareAdapter=false. Missing devices or queue creation failures throw; partial state releases its owned references. Objective-C types remain private, with explicit retain/release ownership. The lifecycle contract supports duplicate-initialization rejection, idempotent shutdown and reinitialization.

Metal accepts headless initialization or a borrowed native view for the selected platform. RhiSwapchain.Initialize installs a CAMetalLayer on the macOS NSView or adds it as a sublayer of the iOS UIView. See [iOS window scenes](PlatformBootstrap.md#ios-window-scenes). Offline Metal libraries, pipelines and sampled textures with synchronous region updates support the RenderCore/Engine and SlateRhiRenderer editor path.

Run the shared Debug lifecycle test on a desktop host with a compatible graphics driver:

```sh
dotnet test Source/Tools/BuildTool.Tests/BuildTool.Tests.csproj --filter FullyQualifiedName~HostDeviceSupportsInitializationShutdownAndReinitialization
```

The shared probe checks malformed surface rejection, metadata availability,
duplicate initialization, repeated shutdown and reinitialization, headless
swapchain rejection, and RAII cleanup. The Metal swapchain test covers
initialization with a real Cocoa surface.

### Windowless editor regression

Run the same test from the engine root on Windows x64, Linux x64 (including WSL), or macOS arm64:

```powershell
dotnet test Source/Tools/BuildTool.Tests/BuildTool.Tests.csproj --filter FullyQualifiedName~OffscreenEditorTests
```

The test starts the production managed editor layout, renders to an sRGB color
texture with the window target's draw encoder and depth behavior, and uses a
fixed timestep and synthetic PlatformEvent clicks. D3D12, Vulkan and Metal wait
for GPU work and return tightly packed, top-down sRGB RGBA8 pixels. Vulkan copies
an RGBA image to host-visible staging memory and Metal blits a BGRA texture and
converts channel order during readback. The test needs a usable graphics device
or software driver, with no desktop session or screen-capture permissions.

The shared probe adds a Box through the Outliner and verifies that it casts a visible shadow onto a separate
Plane receiver, and that lifting it widens the shadow's transition in both views.
It also checks the default dock layout, both splitter drags and the
Properties minimum width at a smaller extent. It draws the Scene View grid,
checks mesh picking, an axis move through preview, Escape and commit, and
W/E/R switching with planar movement, axis rotation and uniform scale. It
simulates right-button camera movement and mouse look, and checks that Game View
still uses its own camera. It also checks actor rename, cancel and activation,
Box rendering, deletion and recreation, camera replacement
and the no-camera screen. A single Debug fixture build covers the whole sequence.


### Metal presentation

Metal RhiSwapchain owns a two-drawable, framebuffer-only BGRA8Unorm_sRGB CAMetalLayer, tagged with the sRGB color space. It retains the native device state and borrows the view, which must remain alive through swapchain teardown. Initialization rejects headless/uninitialized devices, duplicate initialization, detached views and a view already using a Metal layer. On iOS, shutdown removes the presentation sublayer. On macOS, shutdown restores the previous view layer and layer-backing setting when the swapchain still owns the attached layer. Cocoa layer access and presentation require the main thread.

Present acquires a drawable, encodes a clear/store render pass, schedules presentDrawable and commits the command buffer. It waits for GPU completion and reports command-buffer errors before returning; no submitted GPU commands remain pending across resize or teardown. This serial bootstrap is not a frames-in-flight scheduler. Drawable size follows the requested backing-pixel extent, while layer frame and contentsScale follow the view/window. Hidden or minimized windows skip acquisition even if the caller supplies stale nonzero extents. As with other backends, callers skip BeginFrame for zero extents. A detached presentation view or failed visible-window drawable acquisition throws. Recorded draw commands bind renderer-owned pipelines and vertex buffers, upload constants, and issue triangle-list draws in order.

Run the standalone window test in a graphical macOS session:

```sh
LIBE_MACOS_GUI_TEST=1 dotnet test Source/Tools/BuildTool.Tests/BuildTool.Tests.csproj --filter FullyQualifiedName~MetalSwapchainClearsResizesAndRestores
```

The C# runner enables Metal API Validation and runs one Debug native probe. It exercises clear/present, resize, minimize/restore, CancelFrame, duplicate/headless rejection, native-device retention after RhiDevice.Shutdown, explicit shutdown and RAII layer restoration. No stub pipeline or editor fallback is used. These submission/lifecycle checks do not attempt screenshots.

Enable compositor pixel checks on the same test with screen-capture access:

```sh
LIBE_MACOS_GUI_TEST=1 LIBE_MACOS_PIXEL_TEST=1 dotnet test Source/Tools/BuildTool.Tests/BuildTool.Tests.csproj --filter FullyQualifiedName~MetalSwapchainClearsResizesAndRestores
```

The opt-in adds pixel assertions to the same native run. It requires successful screencapture and matching red, blue and green center pixels after initial display, resize and restoration; capture failure fails the test. Captures live beneath `Artifacts/Bin/Tools/BuildTool.Tests/Debug/net11.0/MetalSwapchainCaptures/<Configuration>/`. On liberty-MacMini, command submission/lifecycle checks passed with Metal validation enabled, but window capture previously returned `could not create image from window`. Displayed pixels and screenshots remain unverified there; the pixel test is not enabled in that environment.

### Metal pipelines and triangle validation

Metal `RhiPipeline` owns `MTLRenderPipelineState` and an optional immutable shared-storage
vertex buffer. It transactionally loads precompiled metallib spans and resolves the named
vertex/fragment functions, reusing the library when both spans refer to the same bytes.
Empty shaders/entry points, wrong shader stages, repeated initialization and an
uninitialized device fail explicitly. Resource state retains the native device. Shader
inputs use float3 position/color at attributes 0/1 and opt-in float3 normals at attribute 2
from vertex buffer 0. Both stages can read up to 32 float constants at buffer 1.
The offscreen test's MSL uses four float4 rows to preserve the CPU row-vector matrix
convention without relying on MSL matrix storage.

The fixed presentation contract is single-sample BGRA8Unorm_sRGB with a Depth32Float attachment, no culling,
triangle lists, top-left pixel viewports/scissors, and depth [0,1]. Straight-alpha blending
uses source-alpha/inverse-source-alpha RGB and one/inverse-source-alpha alpha.
Bufferless shaders use vertex_id. Each draw explicitly binds its own state, including
clearing a previous vertex buffer; constants beyond ConstantCount are zero-filled.
Metal RhiTexture provides single-mip RGBA8Unorm, RGBA8Unorm_sRGB, R16Float, RGBA16Float and RGBA32Float shared-storage textures.
replaceRegion synchronously copies tightly packed top-to-bottom caller pixels before
Initialize returns. The Apple-silicon backend rejects zero/oversized dimensions and
incorrect byte counts before allocation, commits state only after texture and sampler
creation succeed, and retains its native device. Draw binds the optional fragment
texture and nearest/clamp sampler at slots 0, explicitly clearing both on untextured
draws. Recorded commands retain the texture until Present/CancelFrame; the synchronous
Present contract ensures no GPU work survives release. Update validates region bounds
and format-specific byte counts before copying the selected region through replaceRegion.
Draws queued before an update observe the latest contents when Present submits them.
Metal implements the shared RHI formats/update contract without backend-specific public APIs.

Pipeline ownership remains outside the swapchain. Recorded commands retain pipelines
until Present/CancelFrame. Present synchronously waits for command-buffer completion,
so pipeline destruction has no outstanding GPU uses to wait on. Compatible resize or
swapchain recreation reuses the existing pipeline; a future attachment format change
would require rebuilding it. RenderCore and SlateRhiRenderer feed the same pipeline
descriptors and draw constants to Metal. Slate color, images and glyphs, the sky,
the ground grid, and static mesh raster passes build from HLSL on all three backends.
SlateGlyph.hlsl reads numeric float texels with integer coordinates and uses sixteen
Bezier scanline samples along Y. Both fill rules and clipped outlines use the shared
GPU cache. Metal also builds the ray visibility and lighting fragments from
StaticMesh.hlsl.

Run the headless Metal triangle probe on macOS:

```sh
dotnet test Source/Tools/BuildTool.Tests/BuildTool.Tests.csproj --filter FullyQualifiedName~MetalPipelineTests.TriangleDrawsAndRetainsResources
```

One Debug build draws an interpolated triangle, a procedural half-alpha overlay,
and a textured quad into an offscreen target. Pixel readback checks the
row-vector transform, nonzero FirstVertex, RGB interpolation, alpha blending,
and a one-texel update made after recording the draw. The probe also checks invalid
shader and draw input, retry after failed initialization, foreign-device
rejection, recorded pipeline retention through submission and cancellation, and
use of GPU resources after the device wrapper shuts down. Metal API Validation
is enabled. Use the separate Metal swapchain probe for Cocoa presentation and
compositor pixel checks.

D3d12Rhi links Windows SDK d3d12.lib and dxgi.lib. It enables the D3D12 debug layer in Debug when installed, enumerates hardware adapters in DXGI high-performance order, and creates a feature-level 11_0 device and direct command queue. If no compatible hardware device can be created, it tries WARP and marks the adapter as software. Initialization failures retain HRESULT diagnostics. Feature level 11_0 is a bootstrap minimum, not a declaration of advanced rendering features.

VulkanRhi links the system Vulkan loader and needs modern Vulkan headers with portability-enumeration definitions, a Vulkan 1.1+ loader, and a Vulkan 1.1+ device with a graphics queue. On Ubuntu, install libvulkan-dev and an appropriate Vulkan driver, for example mesa-vulkan-drivers. No SDK path is committed. It prefers discrete GPUs, then integrated GPUs, other devices, and CPU devices. It creates an instance, selects a physical device/graphics queue family, and creates a logical device and queue. Linux presentation additionally requires VK_KHR_surface, VK_KHR_xlib_surface, VK_KHR_swapchain and color-attachment usage on swapchain images. Errors include the failing operation and VkResult. Validation layers may be enabled externally through VK_INSTANCE_LAYERS; this bootstrap does not install or require them.

When advertised, VulkanRhi enables VK_KHR_portability_enumeration and its instance flag, and enables a selected device's mandatory VK_KHR_portability_subset extension. This prepares enumeration/device creation for portability drivers such as MoltenVK; Apple still requires actual platform/toolchain/dependency integration. It is not evidence of macOS/iOS support. See the [Khronos portability extension contract](https://docs.vulkan.org/refpages/latest/refpages/source/VK_KHR_portability_enumeration.html). Direct3D device/queue setup follows the [Microsoft initialization flow](https://learn.microsoft.com/en-us/windows/win32/direct3d12/creating-a-basic-direct3d-12-component).

## Draw data and RHI contract

SlateCore prepares clipped UI rectangles, and SlateRhiRenderer turns them into procedural triangle draws with straight-alpha blending. RhiPipelineDesc shader and vertex spans are consumed during pipeline creation; the caller owns the resulting pipeline. Draw commands copy their constants and retain a shared pipeline reference until presentation or cancellation. The current contract supports triangle lists, optional position/color/normal vertices and up to 32 float constants visible to both shader stages, with optional single-texture sampling and depth testing.

RHI validates the shared pipeline and pass contract before the selected backend creates native resources. Backend code validates its shader format and device limits. Vulkan resolves its native pipeline against the target's render pass on first use. A compatible resize reuses it. A format change replaces it only after successful creation and waits for outstanding uses of the old handle before destroying it.

## Shader build

Authored HLSL lives in `Assets/Shaders/`. RenderCore.Module.cs and SlateRhiRenderer.Module.cs declare
ShaderDefinition entries (module-relative Source, EntryPoint, Profile, Name).
Windows/Linux accept vertex/pixel Shader Model 6.0 profiles in this bootstrap and
compiles the selected modules' shaders before native translation units. Rules
still describe data only; they do not execute DXC. Generation shows the authored
shader once under the owning module's Shaders filter and includes the same
configuration-specific generated-header directory used for native compilation.

Windows, Linux and Android accept DXC `lib_6_3` libraries with an empty entry point.
BuildTool embeds DXIL on Windows and SPIR-V on Vulkan and sets
`LIBE_SHADER_RAY_DISPATCH` for the library. Ray generation, closest-hit and miss
exports are declared in HLSL. The Metal `cs_6_5` profile compiles an inline
ray-query compute kernel through SPIRV-Cross and Xcode. The Metal dispatch
resolve opts into shader optimization in Debug through `OptimizeInDebug` for
consistent pixel output.

Install DXC for the build host; `LIBE_DXC` can name its executable explicitly.
Otherwise BuildTool searches PATH, then Windows SDK x64 bins on Windows. Linux
needs a DXC distribution built with SPIR-V support. DXC is required only when the
selected module closure declares shaders. Runtime execution needs no compiler or
source asset path: generated byte arrays are compiled into the executable.

Windows produces DXIL. Linux and Android produce Vulkan 1.1 SPIR-V for `vs_6_0` and `ps_6_0`, with
`-fvk-invert-y` on the vertex shader. This makes the same common NDC coordinates
appear with the same screen orientation under positive-height viewports. Both
use row-major matrix declarations and full-precision 32-bit shader values. The
vertex constant buffer declaration uses `LIBE_PUSH_CONSTANT` from the shared `ShaderPlatform.hlsli`; individual shaders contain no backend preprocessor blocks.
D3D12 rendering now requires Shader Model 6.0 support in addition to the existing
device feature-level minimum.

The `ps_6_5` profile enables `LIBE_SHADER_RAY_QUERY` and targets Vulkan 1.2
SPIR-V with `SPV_KHR_ray_query` on Linux, Android and the Metal translation path.
BuildTool embeds both lighting variants.
The renderer creates the ray variant only on devices that report support.

BuildTool defines `LIBE_SHADER_D3D12`, `LIBE_SHADER_VULKAN` and `LIBE_SHADER_METAL`
as 0 or 1 based on the target backend. Both compile and dependency collection
receive the same arguments. `Assets/Shaders/` beneath the owning project is supplied
with `-I` as a project-relative path (older Linux DXC rejects non-ASCII absolute
include paths). Local quoted includes retain precedence. `ShaderPlatform.hlsli`
validates the backend selection and maps `LIBE_PUSH_CONSTANT(Type, Name, Slot)`
and `LIBE_BINDING(Binding, Set)` to HLSL registers or Vulkan attributes.
Texture and sampler declarations retain their HLSL registers.

For game shaders, the engine's `Assets/Shaders` is the final include directory after
game and module paths. This makes `ShaderPlatform.hlsli` available without a fixed
relative path to the engine. Include-directory membership covers the source
directory and all search roots, so adding/removing an earlier header invalidates cached actions. DXC-reported include content hashes handle edits even when timestamps do not change. The complete command signature includes backend definitions and search paths.

Embedded compiled shader headers use `<Name>.generated.h` on every backend.
Outputs and generated headers stay under
`Artifacts/Obj/<Target>/<Platform>/<Architecture>/<Configuration>/<Module>/Shaders/`.
They are ignored by Git. BuildTool tracks compiler-reported HLSL includes,
input/output content, source-directory membership, compiler identity and flags. DXC dependency lines preserve unescaped spaces and path characters through a dedicated parser.
DXC compilation and `-MD` dependency collection are separate calls because the
installed compilers' dependency mode does not emit object code. Shader actions
run with bounded parallelism and share the native `[N/M]` progress counter;
pending shader producers invalidate their module's native consumers and downstream
archive/link tasks before execution. Failed/cancelled shader work has no reusable
cache state. The existing output-partition lock serializes build/clean operations.

Debug uses `-Od`, Release `-O3`. Windows Debug embeds DXIL debug information;
SPIR-V Debug omits DXIL container/debug flags for compatibility with the installed
Linux DXC. The shader API has no permutations, reflection, include-directory
configuration or separate runtime asset packaging yet.

### Metal libraries

iOS and iOSSimulator use the macOS HLSL profiles for raster and compute passes, plus native
`metal-library` inputs. SPIRV-Cross uses `--msl-ios` for both iOS targets.
BuildTool uses the same SDK and deployment version for native code and Metal,
with an explicit `air64-apple-ios17.0` target for devices and the `-simulator`
suffix for simulator libraries. Rebuild each library for its target.

On macOS, `vs_6_0`, `ps_6_0` and `ps_6_5` HLSL declarations use the same source, entry point
and output name as on Windows and Linux. BuildTool compiles each entry point
with DXC to SPIR-V, translates it with SPIRV-Cross to Metal Shading Language, and
compiles the generated MSL to a separate `.metallib` for each entry point.
The raster pipelines map HLSL `b0`/`b1`, `t0`/`t1` and `s0` in space 0 to
Metal buffers 1/2, textures 0/1 and sampler 0. DXC assigns separate intermediate
descriptor sets per resource type, and SPIRV-Cross preserves the explicit binding
numbers as per-type Metal indices. The ray-effect passes map acceleration
structure `t2` to Metal buffer 2 in its own SPIR-V descriptor set. This pass
uses no shadow-map constant buffer. SPIRV-Cross lowers HLSL inline RayQuery to
Metal's intersection_query. Composition additionally binds AO at texture 5 and reflections at texture 4.
Shadow Map visibility binds the light-space depth texture at texture 6.
Ray transparency binds the opaque snapshot at texture 8 alongside the color atlas at texture 0.

The inline ray-effect and raster ray receiver passes use `ps_6_5`. On macOS, BuildTool enables optimization in
both DXC and the Metal compiler for these shaders in Debug, with Metal line
tables enabled. Unoptimized translation caused GPU faults or inconsistent
pixels in the offscreen probe.

Install a SPIR-V-capable DXC and SPIRV-Cross for macOS builds that include these
HLSL shaders. SPIRV-Cross needs Metal ray-query translation support.
LunarG Vulkan SDK 1.4.350.1 provides a verified toolchain. BuildTool accepts
`LIBE_DXC` and `LIBE_SPIRV_CROSS` overrides or discovers them on `PATH` and
under `VULKAN_SDK`. Generated SPIR-V and MSL stay in the module's shader artifact
directory. The action cache tracks the original HLSL include graph, tool identities
and conversion commands. Metal uses HLSL clip-space Y without the Vulkan inversion.

Modules can also declare native MSL libraries in the same `Shaders` list:

```csharp
Shaders =
[
    new("Private/Example.metal", "", "metal-library", "ExampleLibrary"),
],
```

A native MSL library contains all authored functions, so its EntryPoint is empty.
The `metal-library` profile is available on macOS for authored MSL.

BuildTool discovers `metal`, `metallib`, and the macOS SDK through `xcrun --sdk macosx`.
Install Xcode and its optional Metal Toolchain (`xcodebuild -downloadComponent metalToolchain`).
A missing compiler is a build error; no runtime source-compilation fallback is used.
The compiler uses MSL 3.0, explicit SDK selection, warnings as errors, Debug `-O0`
with line tables, and Release `-O3`. It produces `.air` and then `.metallib`, and embeds
library bytes as `libe::shaders::k<Name>` in `<Name>.generated.h`, under the same ignored
per-module output directory as other shader backends. A renderer may use the same
embedded library to resolve both vertex and fragment functions by name.

Compilation and library linking form one Shader task in the existing bounded-parallel
shader phase, before native consumers. The signature includes compiler version,
compiler/linker content, SDK path, commands, and include-search membership. Compiler
`-MD` Make dependencies track included user and system files by content; failed or
cancelled work cannot leave reusable cache state. `.air` is an intermediate, while
`.metallib` and the embedded header are required cached outputs.

`MetalShaderBuildTests` runs Debug/Release builds on a Mac host, loads the embedded
library through Metal, resolves vertex/fragment functions, and checks no-op builds,
include edits with preserved timestamps (including spaces and special characters
in paths), deleted libraries/headers, and compiler failure/recovery. Run:

```sh
dotnet test Source/Tools/BuildTool.Tests/BuildTool.Tests.csproj --filter FullyQualifiedName~MetalShaderBuildTests
```

These tests require a Metal device but no GUI session; they do not verify drawn pixels
or implement Metal RhiPipeline. Non-Mac hosts report the native library test as Skipped.

## Color composition

Windows/Linux/macOS shader RGB, clear colors and Slate colors are linear light; alpha and glyph coverage are linear opacity. Presentation uses sRGB attachments so blending decodes the destination, combines in linear light, then encodes the output RGB. D3D12 retains the required UNORM flip-model resource format but uses an explicit UNORM_SRGB RTV and matching PSO. Vulkan selects an SRGB attachment format plus SRGB_NONLINEAR color space and rejects unsupported surfaces instead of silently doing nonlinear blending. Metal uses BGRA8Unorm_sRGB for both layer and pipeline, with the layer explicitly tagged sRGB. Rgba8Srgb textures decode image RGB at sampling; Rgba8Unorm and Rgba32Float remain unconverted. LoadTexture assumes sRGB without ICC management.

## Editor redraws

The editor keeps the last presented image in each window. Input routing,
background build and asset refresh polling, layout, properties and view updates
continue on the owner thread. After updating the views, an idle window skips
Slate paint, scene capture, render-thread submission and presentation. A bounded
16 ms native event wait avoids spinning when every window is idle. Main-window
input can wake the wait early. Independent X11 connections and background work
are checked again on timeout.

A visible Scene View with Animation Preview enabled renders continuously.
Hiding its tab pauses preview time. PIE runs continuously, as does the main
window while the GPU Profiler tab is active. Standalone games and overlays
that use the default `EngineOverlay::GetFrameMode()` retain continuous rendering.
Changes to the camera, selection, widgets, settings, layout and native window
damage request fresh frames. An edit may affect another window, so workspace
requests also reach detached tabs.

After a tool modifies the scene directly outside normal editor input or Slate
invalidation, call `engine.RequestRedraw()` on the owner thread. For example,

```cpp
actor->GetTransform().Position = position;
engine.RequestRedraw();
```

Repeated requests coalesce. Custom on-demand overlays implement
`RequestRedraw()` and report `Redraw`, `Continuous` or `Idle` after `UpdateViews()`.
Explicit `TickOffscreen()` calls still return pixels by default. Pass
`OffscreenRenderPolicy::OnDemand` as the last argument to reuse the window
decision and receive an empty vector when the image is unchanged.

## Render thread ownership

The engine owner thread handles platform events, simulation, and Slate layout and paint. After the tick, it captures views, transforms, light and material values, and the Slate draw list into `RenderFrameData`. Mesh geometry, shader bytecode, and glyph outlines use shared immutable storage. The render worker can consume the packet after the owner has edited or destroyed the source objects. Packets never retain engine-managed Object handles. Slate packets can retain RHI texture handles. Keep texture updates on the rendering path and ordered with their draws.

Main and detached editor windows share one render worker and one waiting submission slot. Each submission identifies its window renderer and owns its frame data. Submitting to an empty slot returns immediately. The worker takes the packet before recording and presenting it, leaving the slot free for the next submission. A full slot applies backpressure at submission. Closing or redocking a window cancels its waiting packet and waits for its active render before destroying graphics or native window resources. Other windows retain their pending work. Offscreen pixel readback remains synchronous through the same frame-data contract. GPU resource reuse and retirement still follow each backend's synchronization.

The owner creates and destroys the native window and initializes the renderer before starting the worker. On suspension, the engine drops queued output and lets active rendering finish before entering the idle event wait. On shutdown, it drops queued output and joins the worker before releasing renderer or window resources. The worker reports rendering exceptions to the owner thread. While waiting for the worker, Windows dispatches synchronous DXGI window messages without consuming queued input. Linux enables Xlib threading before opening the display. Metal attaches and detaches its layer on the main thread and can acquire drawables and submit commands from the worker. Vulkan and Metal skip a frame if the drawable extent has changed since capture.

## Presentation and synchronization

Engine begins the frame with a black clear, records the active 3D views and Slate commands, and presents once. A clear-only frame records no draws. The explicit Metal swapchain smoke probe supplies its own clear colors for initial presentation, resize and restore.

D3d12Rhi uses a two-buffer RGBA8 flip-discard DXGI swapchain with sync interval zero and matching feature-detected ALLOW_TEARING flags. The DXGI backbuffer index selects the presentation target independently of the CPU recording slot.

- There is one waiting packet across windows, one active worker and up to two submitted frames per window. Windows checks for a full queue before polling input when a render is active. The owner can still submit to an empty queue immediately. A pending packet is never evidence of GPU completion.
- Each target rotates two slots. A separate submission limit of two caps GPU lead. Submission N uses slot (N-1) modulo slot count. Poll completed fence values in order. Only a busy slot, the submission limit, synchronous readback, resize or teardown requires waiting for a target fence. A minimized window submits nothing. Resize drains that target before replacing attachments. An idle target can hold completed resources and samples until the next submission or shutdown.
- Each slot owns a direct allocator/list, shader-visible descriptor heaps, material and palette uploads, timestamps and readback. It pins the pipelines, textures, ray scene, replaced outputs, staging and scratch used by its commands. CPU draw constants and source arrays can expire after encoding. Present returns without a GPU completion guarantee. A failed fence signal prevents reuse.
- The single direct queue orders transitions for shared GPU-only images, deformed vertices and ray surface buffers. In-place BLAS refits use UAV barriers for previous readers and scratch reuse. Dynamic upload and skin revisions, ray geometry and cached tables describe the most recent submitted state. Only the completed fence authorizes freeing resources. Synchronous texture uploads can still serialize a cache miss.
- With profiling enabled, read `renderer.GetGpuProfiler()->Read()`. `SampleNumber` counts publications within a capture. `FrameId` identifies the original D3D12 target submission across captures. `QueueDepth` counts outstanding submissions including this one at execute. `WaitReason` and `WaitFence` identify backpressure. `Timeline` uses steady-clock nanoseconds. The main desktop loop stamps input capacity wait and simulation start, the worker stamps handoff and render start, and D3D12 stamps encode, execute and Present. GPU Total query endpoints are aligned using queue clock calibration. Zero indicates an unavailable marker. GPU end is not display scanout. Neither reading the profiler nor publishing completed slots waits for timing data.

VulkanRhi creates an Xlib surface during device selection, then a swapchain using a supported presentation mode, command pool/buffer, acquire semaphore, submission fence, and one present-wait semaphore per swapchain image. It uses a Vulkan 1.1 render pass with a clear load operation, image views/framebuffers and vkCmdDraw when requested. Explicit transitions enter/leave COLOR_ATTACHMENT_OPTIMAL; the acquire wait and first transition both use COLOR_ATTACHMENT_OUTPUT. Framebuffers, views and the render pass are recreated together. Pipelines are prepared on demand against the current surface format and reused across compatible resize operations. Graphics and presentation use the same validated queue family. Per-image present semaphores are reused through reacquisition, not merely through the submission fence. Supported surface extent, format, image count, alpha mode and usage are queried. Resize, VK_ERROR_OUT_OF_DATE_KHR and VK_SUBOPTIMAL_KHR trigger recreation; zero extents defer it. Device-idle waits protect recreation/teardown. Surface/device loss is an explicit failure; recovery is future work.

SkyRenderer draws a screen-space triangle clipped to the active view. Its vertex shader uses the camera rotation and projection scale to reconstruct world-space ray directions. The fragment shader shades the horizon, sky gradient, and sun. Camera translation leaves the sky unchanged. The renderer owns its pipeline. HLSL and Metal share the color calculation. The default sky uses the same directional light as the opaque mesh pass. The sun disc and glow follow the direction toward the light source, while color and intensity tint the sky contribution. As the sun approaches the horizon the sky shifts through a warm sunset. Lowering the sun further fades to a dark blue sky with world-space stars. With no light or zero intensity the dim sky gradient remains. This procedural backdrop uses no texture and leaves mesh ambient lighting unchanged. GroundGridRenderer shares the sky's view-ray setup. It also passes the camera position and shades ray intersections with the world XZ plane. The grid has 1-unit minor lines, 10-unit major lines, colored axes, and an origin marker. Derivative-based coverage and distance fade soften distant lines. Only the Scene View asks Engine to record this pass.

Continuous rendering has no engine sleep or fixed FPS ceiling. D3D12 presents with sync interval zero and matching feature-detected ALLOW_TEARING flags on creation, resize and presentation, disabling explicit VSync; compositor/driver/display policies and the bounded GPU queue can still limit throughput. Vulkan now queries surface present modes on every swapchain recreation and prefers IMMEDIATE, then MAILBOX, then FIFO; Metal sets CAMetalLayer.displaySyncEnabled to NO. Unsupported modes are never forced, and compositor/drawable availability can still limit throughput. See [FrameThroughput.md](FrameThroughput.md) for the measured Windows sleep/VSync comparison. Zero drawable extent switches to OS event wait; resumed frames reset the simulation timer so suspended wall time is excluded. Pending events return immediately from WaitForEvents. A general scheduler remains future work. Win32 background erasure is suppressed so GDI cannot paint over the swapchain.

Before FPS-cap removal, validation on 2026-11-21 covered Windows Debug D3D12 and WSL Linux Debug software Vulkan black-clear/triangle/numeric-FPS probes, three resizes, suspend/restore, camera movement, paced CPU use and clean close. Current uncapped validation is recorded in FrameThroughput.md. Editing projects were regenerated. The macOS probe expectations were updated to the same scene, but this cleanup was not run on macOS.

## Linux and macOS presentation policy

The Linux/macOS delay audit on 2026-11-21 found explicit VSync configuration remaining after the shared engine sleep was removed: Vulkan hard-coded FIFO and Metal enabled layer display synchronization. Vulkan now enumerates the surface's supported modes (including VK_INCOMPLETE retry handling) and selects IMMEDIATE first, MAILBOX second, and guaranteed FIFO as the final fallback. An empty returned list is an error. The selection is repeated after resize/out-of-date recreation, along with the existing surface-capability checks. IMMEDIATE avoids a requested vertical-blank wait; MAILBOX still presents at vblank but can replace its pending image rather than maintaining a FIFO backlog. See the [Khronos WSI contract](https://docs.vulkan.org/spec/latest/chapters/VK_KHR_surface/wsi.html).

Metal sets displaySyncEnabled=NO, using the existing presentDrawable call without presentAtTime or afterMinimumDuration scheduling. See [Apple's displaySyncEnabled contract](https://developer.apple.com/documentation/quartzcore/cametallayer/displaysyncenabled). No new frame cap, timer, sleep or performance instrumentation was introduced. The idle editor wait described above is separate from continuous frame pacing.

GPU resource synchronization is retained. Vulkan waits for its single command buffer's prior submission fence before reuse, uses image-acquire/present semaphores, and waits for device idle during recreation, pipeline replacement or resource teardown. Metal waitUntilCompleted preserves the synchronous texture-update and resource-lifetime contract, and reports command-buffer errors. Drawable acquisition can also block when the available pool is exhausted. These are resource/queue back-pressure, not fixed-duration CPU sleeps or a VSync policy. Removing them safely requires a separate frames-in-flight/resource-lifetime design; simply deleting them could race texture writes or reuse in-flight resources.

Validation used no performance measurements: Windows Debug regression and WSL Linux Debug visible-window checks passed for black clear, triangle, numeric FPS, resize, suspend/restore, camera movement and close. Linux also passed with Khronos validation plus synchronization validation enabled. On macOS arm64, the former Debug/Release editor window suite and MetalSwapchainClearsResizesAndRestores passed (four cases) with Metal API Validation. Existing supported-mode fallback paths are selected by queried capabilities; FIFO-only and MAILBOX-only surfaces were not forced for testing. Generated editing projects were refreshed by the normal editor scripts. WSL establishes the software Vulkan path, not every Linux driver/compositor, and display configuration can still constrain presentation.

## Validation and current limits

`Scripts/BuildEditor.ps1 -Platform Windows|Linux -SmokeTest` opts into native window
integration checks. The smoke observes one Win32/X11 mouse click via the presented
tab accent, then verifies resize, suspend/restore, suspended CPU wait and native
close. With a game manifest it also verifies native text editing and the project
window title. On Windows the same run checks native IME result delivery. Windows captures the composited desktop and Linux reads the mapped
X11 drawable. On pixel timeout it saves a failure PNG under
`Artifacts/Tests/EditorSmokeTest/<Platform>/<Configuration>/`. The tool's optional
second argument overrides this directory and its optional third argument supplies
the game manifest. A visible desktop or WSLg session is required.

C# ShaderBuildTests verify no-op builds, HLSL include content changes even with preserved timestamps, deleted generated headers, invalid output names and compiler failure/recovery. C# RhiTests verify platform graphs and compile/run a native host lifecycle probe, including rejection of swapchains on headless/uninitialized devices. The host graphics test has Category=Graphics and requires a compatible device/software driver. Use dotnet test with --filter Category=Graphics to run it alone, or --filter Category!=Graphics when explicitly validating only non-graphics tests. A skipped category is not a graphics pass.

For Vulkan synchronization validation after a Linux Debug script build, run inside WSL from the project root:

```sh
VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation \
VK_LAYER_ENABLES=VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT \
./Artifacts/Bin/Tools/EditorSmokeTest/Linux/x64/Debug/EditorSmokeTest \
  ./Artifacts/Bin/EditorEngine/Linux/x64/Debug/libe.EditorEngine/libe.EditorEngine \
  ./Artifacts/Tests/EditorSmokeTest/Linux/Validation
```

The validation layer must be installed. In Windows Debug, the available D3D12 debug layer is enabled and its info queue is checked for error/corruption messages after GPU completion. The probe drains both stdout and stderr and fails on validation errors/VUID diagnostics, in addition to pixel/process failures. The loader/layer must actually be available; an ordinary smoke pass is not proof that validation layers ran. WSL currently uses Mesa llvmpipe (CPU Vulkan), so these results establish presentation correctness rather than hardware acceleration/performance.

Validated on 2026-11-15:

- Windows x64 MSVC: Debug and Release visible triangle/background pixels, three
  resizes, suspend/restore, idle wait and clean close. Debug confirmed the D3D12
  debug layer was enabled; no error/corruption messages were reported.
- WSLg/Linux x64: Clang 20 Debug and GCC 15 Release passed the same window probes
  on Mesa llvmpipe. Vulkan validation plus synchronization validation passed;
  the loader log confirmed Khronos validation insertion. Generated Release
  vertex/pixel SPIR-V also passed `spirv-val --target-env vulkan1.1`.
- All 49 C# tests passed. Shader integration tests include a project root with
  spaces/non-ASCII characters and an include filename containing a space.
- Unchanged Windows and Linux Release builds reported zero pending tasks.

The current desktop backends are D3D12 on Windows, Vulkan on Linux and Metal on macOS. Indexed draws, a general render graph, HDR display output, frames in flight, and device-loss recovery remain future work. The Vulkan window path requires color-attachment swapchain images and one queue family supporting both graphics and presentation. Vertex buffers use upload or host-visible memory.

References: [Direct3D 12 swapchains](https://learn.microsoft.com/en-us/windows/win32/direct3d12/swap-chains), [Khronos present semaphore lifetime](https://docs.vulkan.org/guide/latest/swapchain_semaphore_reuse.html).
