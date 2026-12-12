#pragma once

#include "GlyphOutline.h"
#include "NativeGameApi.h"
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <vector>

namespace libe
{
    // Face-wide unscaled metrics in em units; ascender/descender use Y-up signs.
    struct FontMetrics
    {
        float Ascender;
        float Descender;
        float LineHeight;
    };

    struct GlyphBitmap
    {
        uint32_t GlyphIndex = 0;
        uint32_t Width = 0;
        uint32_t Height = 0;
        int32_t BearingX = 0;
        int32_t BearingY = 0;
        float AdvanceX = 0;
        // Top-to-bottom tightly packed 8-bit coverage. Spaces may have no pixels.
        std::vector<std::byte> Coverage;
    };

#if PLATFORM_WINDOWS && defined(LIBE_NATIVE_GAME_HOST)
#pragma warning(push)
#pragma warning(disable: 4251)
#endif
    // CPU-only Unicode outline font face. Owns its encoded font data; UI-thread confined.
    class LIBE_GAME_API FontFace final
    {
    public:
        explicit FontFace(std::span<const std::byte> data);
        explicit FontFace(const std::filesystem::path& path);
        ~FontFace() noexcept;
        FontFace(const FontFace&) = delete;
        FontFace& operator=(const FontFace&) = delete;
        FontFace(FontFace&&) = delete;
        FontFace& operator=(FontFace&&) = delete;

        bool HasGlyph(char32_t codePoint) const noexcept;
        // Cached by resolved glyph index within this face; no rasterization, scaling or hinting.
        std::shared_ptr<const GlyphOutline> GetOutline(char32_t codePoint);
        // FreeType automatic NORMAL grid fitting at this exact pixel size; cached separately.
        std::shared_ptr<const GlyphOutline> GetHintedOutline(char32_t codePoint, uint32_t pixelHeight);
        void ClearOutlineCache() noexcept;
        FontMetrics GetMetrics() const noexcept;
        // Legacy kern-table adjustment in em units, not OpenType shaping/GPOS.
        float GetKerning(uint32_t leftGlyphIndex, uint32_t rightGlyphIndex) const;

        // CPU reference/utility path. Missing code points throw; no fallback or shaping is performed.
        GlyphBitmap Rasterize(char32_t codePoint, uint32_t pixelHeight);

    private:
        struct State;
        std::unique_ptr<State> m_state;
    };
#if PLATFORM_WINDOWS && defined(LIBE_NATIVE_GAME_HOST)
#pragma warning(pop)
#endif
}
