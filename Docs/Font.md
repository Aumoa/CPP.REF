# Outline-cached direct GPU glyph rendering

The default text rendering strategy is to cache font outlines and evaluate them directly in the destination render pass. There is no rasterized glyph atlas or SDF in this path. `libe.Font` remains CPU-only and independent of Engine, Slate, RHI and managed Object.

## CPU outline cache

FontFace owns encoded font data and a private FreeType library/face. Memory input is copied; filesystem paths preserve native Unicode handling. All face and cache operations belong to the owning UI thread. `GetOutline(char32_t)` resolves a Unicode scalar to the actual glyph index and caches an immutable `shared_ptr<const GlyphOutline>` per glyph index within that face. Repeated lookups reuse the same object, independent of requested display sizes. Returned outlines remain valid after ClearOutlineCache or face destruction. Cache clearing releases ownership without invalidating existing handles. No automatic eviction/budget is implemented yet.

Outlines contain advance, bounds and quadratic Bezier segments in em units with Y increasing downward. There is no display-size scaling or grid hinting during extraction. Lines use midpoint controls. TrueType quadratics are retained and split at Y extrema; horizontal segments cannot cross the horizontal winding ray and are omitted. Cubic outlines are adaptively converted to quadratics with a component-wise control-hull error bound of 1/65536 em per subcurve (at most 0.0625 pixels at the 4096px display-size limit, before floating-point error). Work limits reject excessive curves or recursion. Contours are closed, and the font's nonzero/even-odd fill rule is retained. Thirty-two horizontal bands store the indices of potentially intersecting curves, so a sample does not scan the entire glyph.

Missing characters and invalid scalars throw. Spaces have advance but no drawable curves. Font fallback, variation controls, shaping, bidirectional layout, line measurement/wrapping and TextBlock remain future work. String remains UTF-16; a future string layer must decode surrogate pairs into scalars. HarfBuzz integration will require glyph-index lookup after shaping. `Rasterize` and GlyphBitmap remain CPU reference/utility APIs and are not called by the engine's font rendering path.

## GPU data cache and draw path

SlateCore passes shared outline handles and source coordinates through common CPU preparation. Source coordinates are normalized UVs for images and em coordinates for glyphs. Clipping adjusts the source range along with geometry. SlateNullRenderer performs this same preparation and retains the outline handles without creating GPU resources.

SlateRhiRenderer caches GPU data by shared outline identity. A cache miss serializes the curves and band ranges into one RGBA32Float data texture per glyph; texels hold numeric coordinates and indices, never coverage pixels or distances. D3D12 and Vulkan upload through the generic RhiTexture API. A cache hit reuses this data at every size/color without extraction, conversion or upload. The renderer borrows the RhiDevice wrapper for cache-miss resource creation, so that wrapper must remain alive and initialized until renderer shutdown. Explicit ClearGlyphCache and Shutdown release cached ownership; already recorded RHI draws retain their data textures until submission/cancellation. Automatic GPU eviction and batched shared storage remain future work.

SlateGlyph.hlsl draws a bounding quad and loads curve data with integer texel reads. It selects the sample's Y band, solves each relevant monotone quadratic crossing, and evaluates the fill rule. Four-by-four coverage samples per pixel provide antialiasing. The resulting straight-alpha color is blended directly into the current target after the 3D pass. There is no intermediate glyph image. GPU work still runs when a frame is redrawn; this is a correctness bootstrap, not a measured performance improvement over bitmap atlases.

GlyphWidget is a single-glyph leaf using a bounding-box origin and one-pixel antialias margin. PixelHeight scales em coordinates and is limited to (0,4096]. Baseline positioning/advance-based text composition belongs to a future text layout layer. The current target is the window swapchain; a general offscreen render-target API is not implemented. Tiny-text hinting, analytical antialiasing, LCD subpixels, gamma-correct blending, color emoji and transform/perspective support remain future work.

## Dependency and licensing

FreeType 2.14.3 is vendored at commit `0a0221a1347e2f1e07c395263540026e9a0aa7c7`. ThirdParty.FreeType imports BASE_SRCS from the pinned upstream CMakeLists.txt and compiles its C sources as C17. See [CMakeImport.md](CMakeImport.md) for the bounded static importer and rule overrides. BuildTool directly invokes the compiler; it does not invoke CMake or MSBuild for FreeType. The local rule retains a small TrueType/CFF/SFNT module registration list and grayscale rendering, disables optional compression/image/shaping integrations, and selects portable upstream stdio/debug implementations rather than configure-generated platform headers. Local MSVC warning exclusions do not propagate to engine consumers. Upstream source is unmodified; local options live under ThirdParty/FreeType/Build. This configuration does not promise every font container or color font. The tested font is TrueType.

This project uses the FreeType License in `ThirdParty/FreeType/docs/FTL.TXT`, with original notices retained. Portions of this software are copyright © 2026 The FreeType Project (https://freetype.org). All rights reserved.

Abel Regular uses SIL Open Font License 1.1. ThirdParty/Abel retains its OFL notice and pinned source URL. `include/AbelRegular.inc` encodes the unmodified font file bytes for compile-time embedding. ThirdParty.Abel is a separate diagnostic/test dependency, not an implicit dependency of Font. Embedding avoids depending on a working directory or installed OS font; general asset packaging remains future work.

## Diagnostic and validation

The editor displays A, O and S at 64px and the same A outline at 24px. A cropped copy of O at the right edge checks that clipping preserves shape and scale. All glyphs use the direct GPU path alongside the existing triangle, solid/alpha rectangles and diagnostic image. Abel bytes remain embedded, so the diagnostic is independent of OS fonts and working directory.

C# xUnit FontFaceTests compiles/runs a native CPU probe. It checks cache identity across raster sizes, cache clearing and retained-handle lifetime, curved/monotone segments, band membership, empty glyphs, synthetic cubic conversion against its analytical enclosed area, invalid input and the existing CPU reference rasterizer. The synthetic case exercises cubic conversion without claiming full CFF-font coverage. SlateCoreTests covers shader ownership, widgets and GPU-free preparation with outline clipping. ImageTextureTests checks float-data texture initialization/update and byte-count/format rejection as well as image decoding. GUI smoke tests inspect A coverage, O's counter/strokes, S and smaller-A output, and pixel agreement between full and cropped O, before/after resize and suspend/restore.

Validated on 2026-11-21: Windows Debug D3D12 and WSL Linux Debug Vulkan passed the visible-window probes; the six focused xUnit integration tests passed on each host. Both new SPIR-V stages passed spirv-val, and the Linux visible-window probe passed with the Khronos validation layer and synchronization validation enabled.

Use Scripts/BuildEditor.ps1 -Platform Windows|Linux -Configuration Debug -SmokeTest. Captures stay beneath Artifacts/Tests/EditorSmokeTest. WSL uses software Vulkan; it establishes correctness on that path, not hardware GPU performance. Real Korean fonts and production CJK workloads require further quality/performance validation; the bundled Abel diagnostic is Latin only.

API references: [FreeType outline decomposition](https://freetype.org/freetype2/docs/reference/ft2-outline_processing.html), [glyph retrieval](https://freetype.org/freetype2/docs/reference/ft2-glyph_retrieval.html).
