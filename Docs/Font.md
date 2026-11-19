# Font rasterization bootstrap

`libe.Font` is a CPU-only native module, independent of Engine, Slate, RHI and managed Object. `FontFace` owns encoded font data and a private FreeType library/face. Construct it from encoded bytes or a `std::filesystem::path`; memory input is copied and may be released immediately. Filesystem paths preserve native Unicode handling. Face operations are confined to the owning UI thread.

`Rasterize(char32_t codePoint, uint32_t pixelHeight)` selects a Unicode scalar, loads its outline and renders grayscale coverage using FreeType's normal rendering mode. The owned `GlyphBitmap` contains glyph index, dimensions, signed pixel bearings, horizontal advance in pixels and tightly packed top-to-bottom 8-bit coverage. Bearings describe baseline-relative placement; advance is not bitmap width. Spaces can have no pixels and still advance. Results own their pixels independently of subsequent rasterization or face destruction. Heights are limited to 1..4096 pixels in this bootstrap.

Malformed fonts, non-scalable faces, invalid scalars, missing characters and unsupported bitmap modes throw. Fallback, shaping, bidirectional layout, kerning, line measurement/wrapping, glyph caching, atlas allocation and TextBlock remain future work. A future string layer must decode UTF-16 surrogate pairs before passing scalars; `String` remains UTF-16. HarfBuzz will require a glyph-index-oriented path rather than treating one scalar as one positioned glyph.

## Dependency and licensing

FreeType 2.14.3 is vendored at commit `0a0221a1347e2f1e07c395263540026e9a0aa7c7`. ThirdParty.FreeType imports BASE_SRCS from the pinned upstream CMakeLists.txt and compiles its C sources as C17. See [CMakeImport.md](CMakeImport.md) for the bounded static importer and rule overrides. BuildTool directly invokes the compiler; it does not invoke CMake or MSBuild for FreeType. The local rule retains a small TrueType/CFF/SFNT module registration list and grayscale rendering, disables optional compression/image/shaping integrations, and selects portable upstream stdio/debug implementations rather than configure-generated platform headers. Local MSVC warning exclusions do not propagate to engine consumers. Upstream source is unmodified; local options live under ThirdParty/FreeType/Build. This configuration does not promise every font container or color font. The tested font is TrueType.

This project uses the FreeType License in `ThirdParty/FreeType/docs/FTL.TXT`, with original notices retained. Portions of this software are copyright © 2026 The FreeType Project (https://freetype.org). All rights reserved.

Abel Regular uses SIL Open Font License 1.1. ThirdParty/Abel retains its OFL notice and pinned source URL. `include/AbelRegular.inc` encodes the unmodified font file bytes for compile-time embedding. ThirdParty.Abel is a separate diagnostic/test dependency, not an implicit dependency of Font. Embedding avoids depending on a working directory or installed OS font; general asset packaging remains future work.

## Diagnostic and validation

Engine rasterizes A at 64 pixels, converts coverage into straight-alpha white RGBA8, initializes a transparent texture, and updates its interior at offset (1,1). The untouched one-pixel border remains transparent. ImageWidget displays the texture at (32,256) using the existing Slate image shader, after the 3D triangle. This is a single-glyph diagnostic, not an atlas implementation.

The C# xUnit FontFaceTests compiles/runs a native CPU probe checking source ownership, deterministic rerasterization across sizes, solid/partial coverage, bearings/advance, spaces, Unicode filesystem paths, invalid/missing fonts, missing/invalid scalars and invalid sizes. ImageTextureTests additionally checks update rejection, repeated upload and use after device-wrapper shutdown. GUI smoke probes verify solid, partially covered and transparent glyph pixels alongside the existing image and triangle, including resize and suspend/restore.

Windows Debug D3D12 and WSLg Linux Debug Vulkan passed these probes. WSL uses software Vulkan; no hardware-GPU, Apple or mobile claim is made. Coverage uses the current UNORM Slate blend path. Gamma-correct text, LCD subpixel rendering, distance fields and color emoji remain future work.

API references: [glyph retrieval and rendering](https://freetype.org/freetype2/docs/reference/ft2-glyph_retrieval.html), [FreeType tutorial](https://freetype.org/freetype2/docs/tutorial/step1.html).
