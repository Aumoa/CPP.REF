# Outline-cached GPU glyph rendering

The default text rendering strategy caches font outlines and evaluates GPU coverage. Glyph coverage may be reused within a Record call when repetition exists and all keys fit; otherwise the whole call renders directly. There is no persistent rasterized glyph atlas or SDF. `libe.Font` remains CPU-only and independent of Engine, Slate, RHI and managed Object.

## CPU outline cache

FontFace owns encoded font data and a private FreeType library/face. Memory input is copied; filesystem paths preserve native Unicode handling. All face and cache operations belong to the owning UI thread. `GetOutline(char32_t)` resolves a Unicode scalar to the actual glyph index and caches an immutable `shared_ptr<const GlyphOutline>` per glyph index within that face. Repeated lookups reuse the same object, independent of requested display sizes. Returned outlines remain valid after ClearOutlineCache or face destruction. Cache clearing releases ownership without invalidating existing handles. No automatic eviction/budget is implemented yet.

Outlines contain advance, bounds and quadratic Bezier segments in em units with Y increasing downward. The default GetOutline path performs no display-size scaling or grid hinting during extraction.

`GetHintedOutline(codePoint, pixelHeight)` is the opt-in comparison path. It uses FreeType's automatic hinter with NORMAL grayscale targeting (`FT_LOAD_FORCE_AUTOHINT | FT_LOAD_TARGET_NORMAL | FT_LOAD_NO_BITMAP`), never FT_Render_Glyph. The local FreeType module list explicitly registers autofit. Native bytecode hinting is not the selected comparison mode. The cache key is glyph index plus exact integer pixel height (1..4096), separate from size-independent outlines. Scaled 26.6 coordinates and advance are normalized back to em units; PixelHeight records their intended size. GlyphWidget rejects drawing them at another size. A future hinting-mode option must also enter the cache key. Cache clearing and retained-handle lifetime apply to both modes. Lines use midpoint controls. TrueType quadratics are retained and split at Y extrema; horizontal segments cannot cross the horizontal winding ray and are omitted. Cubic outlines are adaptively converted to quadratics with a component-wise control-hull error bound of 1/65536 em per subcurve (at most 0.0625 pixels at the 4096px display-size limit, before floating-point error). Work limits reject excessive curves or recursion. Contours are closed, and the font's nonzero/even-odd fill rule is retained. Thirty-two horizontal bands store the indices of potentially intersecting curves, so a sample does not scan the entire glyph.

Missing characters and invalid scalars throw. Spaces have advance but no drawable curves. TextBlock accepts ordered fallback faces for per-scalar glyph lookup. Variation controls, shaping, bidirectional layout and automatic line wrapping remain future work. TextBlock decodes UTF-16 surrogate pairs into scalars before lookup; malformed UTF-16 is rejected without changing String storage semantics. HarfBuzz integration will require glyph-index lookup after shaping. `Rasterize` and GlyphBitmap remain CPU reference/utility APIs and are not called by the engine's font rendering path.

## GPU data cache and draw path

SlateCore passes shared outline handles and source coordinates through common CPU preparation. Source coordinates are normalized UVs for images and em coordinates for glyphs. Clipping adjusts the source range along with geometry. SlateNullRenderer performs this same preparation and retains the outline handles without creating GPU resources.

SlateRhiRenderer caches GPU data by shared outline identity. A cache miss serializes the curves and band ranges into shared append-only RGBA32Float pages; texels hold numeric coordinates and indices, never coverage pixels or distances. D3D12 and Vulkan upload through the generic RhiTexture API. A cache hit reuses size-independent data at every size/color (hinted data only at its exact size) without extraction, conversion or upload. The renderer borrows the RhiDevice wrapper for cache-miss resource creation, so that wrapper must remain alive and initialized until renderer shutdown. Explicit ClearGlyphCache and Shutdown release cached ownership; already recorded RHI draws retain their data textures until submission/cancellation. Normal pages contain 512 × 128 texels (1 MiB) and allocate on demand; an oversized glyph gets a page large enough for its records. Each draw carries an exact numeric base offset. Cache misses append whole rows and never overwrite records referenced by queued draws. Clearing the cache releases the page list as well as glyph entries, while recorded commands retain their pages. This is shared numeric curve storage, not a coverage atlas. Automatic GPU eviction and draw batching remain future work.

CPU data preparation normalizes each unique curve to increasing Y before duplicating its band references. Each curve still occupies two RGBA32Float texels: `(a, b, c, k)` and `(minY, maxY, inverseHeight, direction)`. X uses the polynomial `a*t*t + b*t + c`. The Y control ratio `k` is in [0,1]; direction retains the original contour sign (+1/-1), so reversing a segment for solving never changes winding or holes. The CPU computes reciprocals and coefficients once on a GPU-cache miss, validating finite representability and rejecting horizontal crossing segments. Font's public outline data remains unchanged.

With `u = clamp((y-minY)*inverseHeight, 0, 1)`, the shader solves `u = 2*k*t + (1-2*k)*t*t` as `t = u / (k + sqrt(max(0, k*k + (1-2*k)*u)))`. A small denominator floor gives t=0 at the stationary start endpoint k=u=0; t is clamped to [0,1]. The same expression handles linear segments (k=0.5) and stationary endpoints without linear/quadratic, sign or root-selection branches. X is evaluated with Horner's rule. Y-range rejection, interval ordering and early termination remain explicit to avoid unnecessary curve solves. Fewer source branches are not a measured GPU speedup.

SlateGlyph.hlsl draws a bounding quad and loads curve data with integer texel reads. It selects the sample's Y band, solves each relevant monotone quadratic crossing, and evaluates the fill rule. For each of sixteen midpoint Y samples, it finds ordered horizontal crossings and integrates the lengths of the filled intervals inside the pixel. Both nonzero winding and even-odd rules are applied before integrating, so holes, overlapping contours and disjoint opposite-facing contours do not collapse into a signed-area sum. Band records are sorted by their midpoint crossing during GPU-cache preparation. At the actual Y sample the shader checks that active crossings remain ordered, then performs one linear winding/area sweep. If their order changes or the final winding is nonzero, it uses the general repeated interval scan. Neither path has a fixed crossing-array limit. Both paths retain nonzero and even-odd semantics, including contour overlap. Horizontal integration preserves sub-quarter-pixel strokes that the former 4x4 point grid could miss. Only X integration is exact; Y still uses sixteen samples and very short horizontal features can still be under-sampled. The normal path is linear in band size per Y sample; the fallback retains the previous worst-case work. Production typography remains future work. The resulting linear-light, straight-alpha color is blended directly into the current target after the 3D pass. Glyphs normally use the transient coverage path below, with direct drawing as the capacity fallback. GPU coverage is rebuilt when a frame is redrawn.

GlyphWidget is a single-glyph leaf using a pixel-rounded bounding-box origin and one-pixel antialias margin. It floors the minimum and ceils the maximum in pixel space, preserving the baseline grid phase rather than moving each outline minimum onto a new grid. PixelHeight scales em coordinates and is limited to (0,4096]. TextBlock provides baseline positioning and advance-based text composition, described below. Desktop window and offscreen frame targets share the draw encoder. RhiFrame supports a narrow R16 float color-only texture pass; this is not a general render graph. Full analytical two-dimensional coverage, LCD subpixels, color emoji and transform/perspective support remain future work. Hinting is opt-in, not a universal quality preference; it changes geometry and spacing at each size.

## Slate GPU optimization measurement

On 2026-12-01 a temporary Development offscreen probe used the production Slate
renderer, Noto Sans and GPU timestamps on an NVIDIA GeForce RTX 5060 Ti. It drew
three editor-like panels and 1,829 glyphs at 2560 × 1350, mostly at 16px, with two
24px labels. Each process rendered 100 frames, discarded 15 warmup frames and
reported the median of the remaining Slate GPU intervals. Readback/CPU time is
outside that interval. Three runs alternated original and optimized executables:

| Run | Original | Shared pages + sorted sweep |
| --- | --- | --- |
| 1 | 0.679136 ms | 0.333568 ms |
| 2 | 0.676544 ms | 0.333568 ms |
| 3 | 0.681952 ms | 0.335328 ms |

The median run improved by approximately 51%. This is a representative text
fixture, not a measurement of the user's complete Chess editor scene or a
cross-GPU guarantee. With the same quad count but no outline shader/texture
binding, the control measured 0.017472 ms. A diagnostic glyph shader that kept
per-glyph texture binding but omitted coverage measured 0.123136 ms. Those
controls only identify costs; they are not supported rendering modes.

The original and final fixture captures matched byte for byte, without reducing
the sixteen Y samples or replacing outline rendering with a bitmap/SDF. Existing
offscreen coverage also checks opposite-facing thin strips, both fill rules,
order changes inside a band, page rollover and queued draws after cache clearing.
The temporary benchmark and raw captures stay under ignored Artifacts; the
measurement above records its scope and result without adding a permanent suite.

## Transient glyph coverage

Within each SlateRhiRenderer::Record call, glyph draws are grouped by shared outline identity,
clipped pixel dimensions and the exact four source coordinates. Those coordinates preserve
pixel phase and clipping. Every key is packed into a scratch attachment, including keys used once;
repeated occurrences reuse that first rasterization.
This keeps final glyphs on one pipeline and texture instead of alternating direct/cached shader
and descriptor heaps. If the complete set cannot fit, the whole
Record call uses the direct curve shader. Colors and opacity are
not part of the key: the R16 float texture stores linear coverage alone, and the existing
straight-alpha/sRGB composition applies the final color in the original draw order.

The coverage pass uses the same sixteen samples and fill rules. Its viewport is the glyph's
pixel rectangle in the scratch texture. Copies use nearest sampling at matching pixel scale;
no scale or phase approximation is introduced. Half-float storage and different GPU interpolation
can change the final 8-bit sRGB value slightly. The representative comparison below differed
by at most one channel level. This is not a promise of bit-exact results for every font/device.

Each Record has a pixel budget of one quarter of its output area. The attachment is at most
1024 pixels wide and 2048 high, with two bytes per pixel; shelf packing may leave unused space.
This is a capacity policy, not an assumption required for correctness. Overflow switches the entire Record call to direct drawing.
Only idle matching allocations are reused across calls/frames: contents and lookup entries
are rebuilt, never trusted from an earlier frame. Recorded texture passes and image draws
retain their resources through completion/cancellation. Multiple Record calls cannot overwrite
one another's pending coverage. ClearGlyphCache releases both numeric and coverage caches
without invalidating queued draws. The cache does not reduce the final glyph draw count.

RhiTextureDesc.RenderTarget currently supports R16Float color attachments. WritesTexture
pipelines have no depth or scene inputs. RhiFrame.DrawToTexture clears, draws, then transitions
the texture for sampling, before Slate composition in the same submission. Upload Update is
not supported on render-target textures. Slate GPU timestamps include both coverage generation
and final composition on D3D12, Vulkan and Metal; there is no readback, additional submission or
CPU wait for the coverage pass. Metal currently misrenders the scalar coverage entry when
compiled without optimization, so only SlateGlyphCoverage opts into OptimizeInDebug on macOS.
The direct color entry keeps its existing configuration policy.

On 2026-12-02 the same 1,829-glyph Development fixture measured approximately 0.34 ms direct
versus 0.21 ms with transient reuse on the RTX 5060 Ti (about 39% less Slate GPU time). Both
paths rebuilt frame work each iteration, using 100 frames and discarding 15 warmups. CPU Record
medians were approximately 0.098 ms versus 0.154 ms after reusing monotonic temporary
lookup storage. These are separate CPU/GPU intervals, not an end-to-end frame-time or Chess-scene
speedup. Three final alternating runs measured:

| Run | Direct GPU | Cached GPU | Direct CPU Record | Cached CPU Record |
| --- | --- | --- | --- | --- |
| 1 | 0.338592 ms | 0.207040 ms | 0.100000 ms | 0.154000 ms |
| 2 | 0.337472 ms | 0.208480 ms | 0.097900 ms | 0.159400 ms |
| 3 | 0.340576 ms | 0.207296 ms | 0.098000 ms | 0.152700 ms |

Temporary executables and captures remain ignored under Artifacts. The existing
offscreen case compares direct/reused coverage with fractional source phases, varying colors
and opacity, multiple recordings, cancellation, allocation reuse and clearing before submission.
Windows D3D12, Linux software Vulkan with synchronization validation, and macOS Metal with API
Validation passed the focused offscreen case. The Windows Development editor target also built
successfully. Real-window presentation and the actual Chess scene were not measured in this change.

## Chess workload calibration

The text-only fixture above did not predict the full editor regression. On 2026-12-02 an
isolated copy loaded the actual ChessOpening scene and saved Chess editor layout at
2560 x 1350, using Development/D3D12 offscreen rendering. Original game files and the
user's layout/state were left untouched. A temporary coverage timestamp split the existing
Slate interval; the final glyph draw order was preserved.

The frame had about 1,331 draws and 1,293 glyph occurrences, but 899 distinct size/source-phase
keys. The partial cache selected only 125 keys/519 occurrences. Cached pixels numbered 14,793
and avoided about 49,091 repeated pixels, while the allocated attachment covered 863,232 pixels.
The main problem was the final draw stream: partial caching increased pipeline changes from
38 to 158 and interleaved numeric/coverage texture descriptor heaps. Cache generation added
about 0.062 ms while the final composition retained most of its original cost. In the first
stable comparison range (frames 40-119), the previous direct path measured approximately
0.39 ms and the partial cache 0.46 ms, reproducing the reported regression.

Rasterizing all 899 keys increased coverage generation to about 0.147 ms, but returned final
pipeline changes to 38 and reduced total Slate to about 0.17 ms in that range. These are
representative offscreen measurements on the RTX 5060 Ti, not a guaranteed displayed-frame
improvement. The implementation now chooses whole-call coverage or whole-call direct drawing.
Longer traces also contained spikes in both old and new paths, even after freezing the Slate
draw data. A concurrent original Chess Release editor (outside the isolated probe) was later
identified consuming about 82% of the GPU 3D engine while the probe was stopped. These runs
therefore include GPU contention; they are not uncontended hardware benchmarks. They establish
the reproduced pipeline-switch regression and the lower-work alternative, not the precise
cause of each spike observed in the user's original application. Stable-range values above
are not p95 or maximum frame times. GPU Profiler currently samples the latest completed frame
at 250 ms UI intervals; it does not display an average or a percentile.

After confirming that the user's editor was Release, the same isolated driver was built in
Release and ran all three paths for 400 frames each. Over frames 40-399, Slate median/p95/max
were 0.389/0.640/0.785 ms for direct drawing, 0.460/0.707/0.920 ms for the partial cache, and
0.170/0.357/0.461 ms for the final whole-call policy. The final coverage-generation median was
about 0.147 ms. GPU contention from the original editor remained; no user process was closed,
paused or reconfigured. The offscreen harness does not measure swapchain presentation. The
new policy passed the focused Windows, Linux and macOS offscreen checks and the Windows
Development editor build. The existing test also exercises capacity failure after partial
packing so fallback cannot retain stale cache coordinates.

### Uncontended editor comparison and unconditional coverage

On 2026-12-02 the original Release editor was confirmed stopped. GPU utilization was about
2% before testing and returned to 0-2% afterward. No user application or global GPU setting
was changed. This removes the previously identified editor workload, not all desktop/driver
activity or GPU scheduling interference.

The isolated ChessOpening scene, saved layout, D3D12 Release build and 2560 x 1350 target
were reused. Three process runs per path used orders direct/partial/all, partial/all/direct,
and all/direct/partial. Each run rendered 700 frames, discarding the first 100: all 1,800
remaining samples per path are included, with no stable-window selection or spike removal.
Slate input was frozen at frame 60. GPU Profiler initially remained disabled so its text was
identical across paths; timing collection was enabled after the snapshot. Thus the frozen
workload has 1,288 final draws, 1,250 glyph occurrences and 856 unique keys, fewer diagnostic
number glyphs than the earlier live-Profiler workload. This is an offscreen edit-mode scene,
not PIE or a swapchain presentation measurement.

Temporary D3D12 timestamps independently bracket coverage generation, final composition and
the whole Slate phase. CPU steady-clock intervals measure SlateRhiRenderer::Record including
Prepare and command-list encoding of both Slate phases. Counters record actual native draw,
PSO-binding and descriptor-heap-binding calls, plus effective changes (first binding counts
as one). Direct mode bypasses coverage lookup/packing. All modes use the same instrumented
binary. An initial pilot queried environment switches per key and inflated CPU time; the
final experiment reads them once per process and repeats every run. Pilot CPU values are
not used below. Temporary hooks are confined to the ignored isolated copy under Artifacts.

All GPU values below are milliseconds; percentiles use linear interpolation over all samples.

| Path / interval | Median | p95 | p99 | Maximum |
| --- | ---: | ---: | ---: | ---: |
| direct / slate | 0.395584 | 0.752629 | 1.025306 | 1.309250 |
| direct / coverage | 0.000000 | 0.000032 | 0.000032 | 0.000032 |
| direct / composition | 0.395552 | 0.752629 | 1.025276 | 1.309220 |
| partial / slate | 0.465536 | 1.156210 | 1.327286 | 1.529090 |
| partial / coverage | 0.061664 | 0.063232 | 0.063840 | 0.066496 |
| partial / composition | 0.403376 | 1.094340 | 1.266780 | 1.468130 |
| all / slate | 0.163488 | 0.555456 | 0.794414 | 1.230500 |
| all / coverage | 0.141472 | 0.506149 | 0.738071 | 1.207620 |
| all / composition | 0.021344 | 0.182624 | 0.321613 | 0.741440 |

CPU values are separate from GPU values and must not be summed into a displayed-frame time.
The actual editor records and encodes on different threads. Encoding includes diagnostic
counter overhead shared by the comparisons.

| Path / CPU interval | Median | p95 | p99 | Maximum |
| --- | ---: | ---: | ---: | ---: |
| direct / cpu_record | 0.065200 | 0.078900 | 0.110700 | 0.199400 |
| direct / cpu_encode | 0.109800 | 0.134835 | 0.184916 | 0.312800 |
| partial / cpu_record | 0.116900 | 0.139320 | 0.195222 | 0.342900 |
| partial / cpu_encode | 0.141700 | 0.174400 | 0.256336 | 0.361500 |
| all / cpu_record | 0.164700 | 0.192825 | 0.241514 | 0.492100 |
| all / cpu_encode | 0.207200 | 0.243115 | 0.312609 | 1.163100 |

Counters are constant for all retained frames:

| Phase / counter | Direct | Partial | All |
| --- | ---: | ---: | ---: |
| cov_draws | 0 | 125 | 856 |
| cov_pso_calls | 0 | 125 | 856 |
| cov_pso_changes | 0 | 1 | 1 |
| cov_heap_calls | 0 | 125 | 856 |
| cov_heap_changes | 0 | 1 | 1 |
| cov_texture_changes | 0 | 1 | 1 |
| compose_draws | 1288 | 1288 | 1288 |
| compose_pso_calls | 1288 | 1288 | 1288 |
| compose_pso_changes | 38 | 158 | 38 |
| compose_heap_calls | 1250 | 1250 | 1250 |
| compose_heap_changes | 1 | 131 | 1 |
| compose_texture_changes | 1 | 131 | 1 |

The partial cache adds about 0.062 ms of coverage generation while its composition median
remains close to direct rendering. Mixed-path state changes coexist with fewer analytical
glyph evaluations, so this three-way comparison alone cannot assign a pure cost to each PSO
or heap switch. Whole-call coverage spends about 0.141 ms generating 856 masks and about
0.021 ms composing them, reducing the total median by about 59%. CPU Record rises from
0.065 to 0.165 ms and command encoding from 0.110 to 0.207 ms: GPU savings have a CPU cost.
The frame-100 direct/all captures differ by at most two 8-bit channel levels.

Spikes remain with fixed draw data and no original editor: direct exceeded 1 ms in 28/1,800
samples, partial in 247/1,800, and all in 5/1,800. All-cache maximum was 1.2305 ms, including
1.20762 ms in coverage and only 0.02288 ms in composition. Other all-cache spikes instead
appeared in composition. Direct drawing also spiked with no cache pass. These are elapsed GPU
timestamp intervals, not CPU recording durations. Fixed work and stable CPU recording rule
out changing glyph counts or a cache miss/upload as the explanation in this experiment.
Scheduling, driver or clock/dependency effects remain candidates; a GPU scheduling trace
would be needed to identify the exact source. Idle utilization alone cannot rule them out.
The third partial run had a higher median (0.891472 ms versus 0.458432/0.454592 ms); it is
retained in every aggregate above. No claim that the cache eliminates worst-case spikes is made.

The production policy now caches every key even when no key repeats. Complete-set capacity
failure alone selects the whole-call direct fallback. The existing offscreen reference uses
a transparent oversized glyph to force that fallback, rather than relying on unique outline
identities to select direct rendering. No renderer or RHI diagnostic API was added.

#### Order-only diagnostic

A second isolated comparison keeps the partial cache's 125 coverage draws, 1,288 final draws,
shader inputs, pipeline-binding call counts and texture-binding call counts unchanged. Within
each uninterrupted text run it stably groups commands by pipeline. This changes painter order,
so it is a diagnostic only: it is not valid for arbitrary overlapping text and is not shipped.
The process binary and frozen input are shared by control/grouped modes. Three alternating
runs per mode retain 600/700 frames each, again all 1,800 post-warmup samples per mode.

Final PSO changes fall from 158 to 49, and heap/texture changes from 131 to 24. Coverage still
uses 125 draws, one PSO and one heap. All native binding calls remain, even when redundant.

| Path / GPU interval | Median | p95 | p99 | Maximum |
| --- | ---: | ---: | ---: | ---: |
| partial / slate | 0.603328 | 0.920894 | 1.119171 | 1.414590 |
| partial / coverage | 0.061888 | 0.063520 | 0.063968 | 0.065056 |
| partial / composition | 0.542272 | 0.859632 | 1.057315 | 1.353020 |
| grouped / slate | 0.381600 | 0.684331 | 0.821731 | 1.079680 |
| grouped / coverage | 0.062016 | 0.063552 | 0.064160 | 0.364064 |
| grouped / composition | 0.319440 | 0.621211 | 0.760033 | 1.018210 |

Grouped total medians in individual runs were 0.383216/0.382368/0.380592 ms versus
0.626768/0.469936/0.530416 ms for the corresponding partial controls. State/draw-order locality
therefore contributes a measurable cost even without changing analytical evaluation count or
native call count. This does not separate PSO switches from heap switches, texture locality
or GPU scheduling; variable tail latency also prevents assigning a universal cost per switch.
The production fix keeps painter order and uses all-key coverage rather than this grouping.

Raw timing CSVs and frame captures are retained locally under the ignored
Artifacts/SlateInvestigation/UncontendedFinal and OrderControl directories. The source policy,
measurement method and aggregate results are tracked here; test-only switches/counters are not.

The updated policy and direct-reference fallback passed the existing Windows D3D12,
Linux software Vulkan (including synchronization validation), and macOS Metal (including
API Validation) offscreen workspace test. The isolated Windows Release probe also built
successfully. No real window was opened. Source membership did not change, so editing
project regeneration was not required.

## TextBlock string layout

`TextBlock` in Slate accepts an owning immutable `String`, a shared `FontFace`, pixel height in (0,4096], and linear-light straight-alpha color. It lays out the current string and retains size-independent outlines and font metrics. SetText replaces its content without recreating the widget; font, size and color are fixed for the widget's lifetime. Painting requires no face lookup, glyph lookup or shaping work. FontFace itself does not cache rasterized glyphs.

```cpp
// font is a shared_ptr<FontFace>, retained for subsequent edits.
TextBlock label(String(u"Hello, Slate!\r\nSecond line"), font, 24.0f, white);
const auto rectangles = label.Paint(32, 32);
renderer.Record(&target, width, height, rectangles);
```

SetText(String) rebuilds layout only when content changes and preserves the widget's Object identity. Invalid UTF-16 or missing-glyph edits leave text, size and painted output unchanged. TextBlock retains shared ownership of FontFace, so edits remain safe after the caller releases its font handle. Metrics, scalar-to-outline results and scaled glyph-pair kerning are cached; layout uses reusable scratch storage. Per-widget lookup caches grow with encountered scalars/pairs until destruction; there is no eviction policy yet. FontFace and GPU outline caches remain separate and reusable.

Paint returns a borrowed span over cached rectangles. Identical origin/content reuses the same data without per-frame allocation or rectangle rebuilding; moving changes clipping/source coordinates using the existing vector capacity. A changed-origin Paint, successful text change or destruction invalidates previously returned spans, so copy explicitly when retaining a snapshot. All widget edits, font access and paint caches remain confined to the owning UI thread.

Paint's signed pixel origin is the top-left line box. The first baseline is at origin Y plus the face ascender scaled by pixel height. `FontFace::GetMetrics()` returns unscaled em ascender/descender (Y-up signs) and face line height. Line spacing uses the larger of line height and ascender-minus-descender to preserve the face's full line box. Glyph curves remain Y-down and already contain bearings; TextBlock does not independently align glyph ink bounds. Pen positions accumulate fractional advances and legacy kern-table adjustments before final pixel-bound rounding; `GetKerning` is unscaled and is not a substitute for GPOS/shaping. Combining marks, ligatures, complex scripts and right-to-left text are not correctly composed by this simple left-to-right layout.

CRLF is one line break; lone CR and LF also break lines. A trailing break reserves an empty final line. Tabs advance to the next multiple of four space advances from the current line origin and reset pair kerning. Spaces advance without emitting draws. GetSize returns maximum logical advance width (including trailing whitespace) and total line-box height, with (0,0) for an empty string; ink/antialias margins can overhang those logical bounds. Layout extents are bounded by signed 32-bit coordinates. Paint clips negative/top-left ink and the signed coordinate ceiling while adjusting source bounds; common Slate preparation then clips to the viewport. This preserves shape and pixel phase instead of stretching clipped glyphs.

String lengths are respected, including embedded nulls. TextBlock requires valid UTF-16 and resolves supplementary characters through one scalar lookup. Scalars absent from every supplied face follow FontFace's explicit exception behavior. The editor supplies available system fallback faces for property and Outliner labels and displays a question mark for any remaining missing glyph. Supporting a code point depends on the selected font. The default path is unhinted; TextBlock does not yet expose the single-glyph hinting comparison option. The bundled Noto Sans font covers Latin diagnostics. CJK coverage in the editor depends on the installed fallback fonts.

The initial TextBlock fixture displayed `libeEngine TextBlock` and `Hello, Slate! 0123` above the triangle/image/glyph diagnostics. The current editor instead uses TextBlock for its FPS overlay: String::Format, a retained FontFace cache, half-second average throughput formatted without decimals at 16px, SetText updates and top-right GetSize-based anchoring. The old diagnostic labels and glyph grid are no longer part of the default scene. NativeRuntimeTests runs TextBlock CPU checks in Debug/Release through the C# xUnit runner, covering advances, spaces, common baselines/descenders, line metrics, CR/LF/CRLF, tabs, fractional placement, origin clipping, extent limits, strict UTF-16, explicit missing-glyph failures and retained-outline lifetime. SlateNullRenderer exercises the same prepared data without GPU work.

TextBlock validated on 2026-11-21: Windows D3D12 and WSL Linux software Vulkan Debug visible-window probes passed, including both text lines, resize, suspend/restore and existing scene diagnostics. NativeTextBlockLayout Debug/Release and the existing FontFace regression test passed on both hosts (three cases each). Editing projects were regenerated with the new header, implementation and test source visible; generated artifacts remain untracked. macOS TextBlock output was not validated in the initial change. Follow-up macOS arm64 checks passed native TextBlock Debug/Release layout, FontFace regression and Debug/Release Metal FPS-overlay pixels; see PlatformBootstrap.md for readiness handling.

## Linear-light composition

Windows uses an RGBA8 sRGB render-target view over the DXGI UNORM flip-model buffers and a matching pipeline attachment format. Vulkan requires a BGRA8/RGBA8 SRGB surface format with SRGB_NONLINEAR color space. Metal uses BGRA8Unorm_sRGB for its pipeline and CAMetalLayer, with the layer color space explicitly set to sRGB. Fragment RGB and clear colors are linear light. The attachment decodes destination RGB before blending and encodes the result on storage. Coverage and opacity stay linear; no power function is applied to alpha. Straight-alpha source-over is retained. A 50% white/red channel over black produces approximately 188 in the displayed 8-bit sRGB image, rather than 128.

RhiTextureFormat::Rgba8Srgb explicitly marks encoded image RGB for hardware decoding on sampling; alpha is unchanged. LoadTexture assumes ordinary decoded images are sRGB (ICC profiles remain unsupported). Rgba8Unorm remains linear numeric/color input, and Rgba32Float remains numeric curve data. This avoids decoding curves or encoding image RGB twice. Slate Color and RHI vertex RGB are linear-light values; callers supplying sRGB color values must convert them at the boundary. No HDR/wide-gamut color-management system is implied.

The editable/cache update was validated on Windows and WSL Linux: Debug/Release native TextBlock and widget ownership probes passed (four cases per host), including managed type/base-type metadata, font lifetime, same-text reuse and failed-edit preservation. Debug editor window probes passed on D3D12 and software Vulkan with integer 16px FPS output, resize, suspend/restore and clean close. Editing projects were regenerated. macOS validation was unavailable because the remote host connection timed out; no macOS pass is claimed for this update.

## Dependency and licensing

FreeType 2.15.0 is vendored at commit `37515cf56ba3349656049edbed89ffc6f6466f2d`. This release contains the upstream fixes for CVE-2026-10701 and CVE-2026-50811. ThirdParty.FreeType imports BASE_SRCS from the pinned upstream CMakeLists.txt and compiles its C sources as C17. See [CMakeImport.md](CMakeImport.md) for the bounded static importer and rule overrides. BuildTool directly invokes the compiler. The local rule retains TrueType/CFF/SFNT/autofit registration and grayscale rendering, disables optional compression, image and shaping integrations, omits the optional Apple HVF driver, and selects portable upstream stdio/debug implementations. Local MSVC warning exclusions apply only to FreeType. Upstream source is unmodified. Local options live under ThirdParty/FreeType/Build.

This project uses the FreeType License in `ThirdParty/FreeType/docs/FTL.TXT`, with original notices retained. Portions of this software are copyright © 2026 The FreeType Project (https://freetype.org). All rights reserved.

Noto Sans Regular uses SIL Open Font License 1.1. ThirdParty/NotoSans retains its OFL notice, pinned source revision and font SHA-256. `include/NotoSansRegular.inc` encodes the unmodified font bytes for compile-time embedding. Editor text, Slate's default TextBlock and font tests use ThirdParty.NotoSans; Font itself has no implicit font dependency. Existing editor system-font fallbacks remain responsible for CJK coverage.

The OFL permits commercial use and bundling with proprietary software while requiring the font's copyright and license notice to accompany redistributed copies. It does not require engine or game code to use the OFL; selling the font by itself is prohibited. Slate stages `Assets/Licenses/NotoSans.OFL.txt` with native builds and packages. Keep this distribution copy identical to `ThirdParty/NotoSans/OFL.txt` when updating the font. Embedding avoids depending on a working directory or installed OS font.

## Historical glyph diagnostic and validation

The following describes the former editor fixture and its completed checks. The current editor shows the dock panels over an empty viewport. The font/widget APIs and focused CPU tests remain available.

The former editor fixture displayed A, O and S at 64px and the same A outline at 24px. Below them is a comparison grid: top to bottom 12, 16 and 24px; A/O/S unhinted on the left, automatic NORMAL hinting on the right. Both sides use the same coverage shader, white color and pixel scale. Two tiny diagnostic lines at x=9 and x=17 combine disjoint 0.1px strips with opposite contour orientations; their 20% coverage is checked for both fill rules. A cropped copy of O at the right edge checks that clipping preserves shape and scale. All glyphs use the direct GPU path alongside the existing triangle, solid/alpha rectangles and diagnostic image (including an sRGB mid-gray texel). Noto Sans bytes remain embedded, so the diagnostic is independent of OS fonts and working directory.

The shared C# xUnit NativeRuntimeTests suite runs Debug/Release CPU probes of the actual packing helper and float shader-equivalent inverse against independent double bisection of the original Bezier, including both directions, stationary endpoints, nearly linear curves and invalid data. GUI probes exercise the actual GPU shader. The same executable runs the FontFace CPU probe in separate processes. It checks cache identity across raster sizes, hinted-size cache separation, cache clearing and retained-handle lifetime, curved/monotone segments, band membership, empty glyphs, synthetic cubic conversion against its analytical enclosed area, invalid input and the existing CPU reference rasterizer. The synthetic case exercises cubic conversion without claiming full CFF-font coverage. The shared suite also covers widgets and GPU-free preparation with outline clipping; shader compilation and window behavior have dedicated checks. ImageTextureTests checks float-data texture initialization/update and byte-count/format rejection as well as image decoding. GUI smoke tests inspect exact thin-strip coverage, linear-light alpha composition, sRGB image round-trip, every hinted/unhinted comparison cell, A coverage, O's counter/strokes, S and smaller-A output, and pixel agreement between full and cropped O, before/after resize and suspend/restore.

Validated on 2026-11-21: Windows Debug D3D12 and WSL Linux Debug Vulkan passed the visible-window probes; all six focused integration tests passed on each host. Glyph vertex/pixel SPIR-V passed spirv-val. The Linux visible-window probe also passed with the Khronos validation layer and synchronization validation enabled. The Windows D3D12 debug layer reported no errors.

The platform-declaration/curve-normalization refactor was also validated on 2026-11-21: Windows and WSL Linux Debug/Release visible-window probes passed. Six focused ShaderBuildTests/NativeGlyphCurveNormalization cases passed on each host; the latter includes both native configurations. Common includes were tested under paths with spaces/non-ASCII characters, content edits with unchanged timestamps, local shadow creation/removal and failure recovery. Glyph vertex/pixel SPIR-V passed spirv-val in both configurations and the Vulkan synchronization-validation probe passed. The Windows Debug diagnostic glyph crop matched the pre-refactor capture pixel-for-pixel. This is correctness evidence, not a GPU timing benchmark.

Use Scripts/BuildEditor.ps1 -Platform Windows|Linux -Configuration Debug -SmokeTest. Captures stay beneath Artifacts/Tests/EditorSmokeTest. WSL uses software Vulkan; it establishes correctness on that path, not hardware GPU performance. Real Korean fonts and production CJK workloads require further quality/performance validation; the bundled Noto Sans diagnostic is Latin only.

Metal now builds SlateGlyph.hlsl using the same packed curve/band data, fill rules
and coverage algorithm as the other backends. On 2026-11-21, the MacBook Pro passed the native CPU font
and texture-format/update tests, plus Debug/Release editor window checks using the same
C# WindowCapture validator as Windows/Linux. Those checks include A/O/S, the hinting
comparison grid, thin strips and clipped/full glyph agreement, after resize and restore.
See [the macOS commands](PlatformBootstrap.md#build-and-run-on-macos). This adds no
bitmap/SDF fallback, common-RHI exceptions, or production typography/performance claim.

After the shared CPU curve normalization change, Metal reads the same Polynomial/Range
texel pairs as HLSL and uses the same rationalized positive-root calculation. The macOS
Debug/Release editor pixel probes and native curve normalization tests validate this layout.

API references: [FreeType outline decomposition](https://freetype.org/freetype2/docs/reference/ft2-outline_processing.html), [glyph retrieval](https://freetype.org/freetype2/docs/reference/ft2-glyph_retrieval.html).
