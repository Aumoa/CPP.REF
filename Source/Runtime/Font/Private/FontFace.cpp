#include "FontFace.h"
#include "GlyphOutlineBuilder.h"
#include <ft2build.h>
#include FT_FREETYPE_H
#include <cstring>
#include <format>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <unordered_map>

namespace libe
{
    namespace
    {
        void Check(FT_Error error, const char* operation)
        {
            if (error != 0)
            {
                throw std::runtime_error(std::format("{} failed (FreeType {}).", operation, error));
            }
        }

        std::vector<std::byte> ReadFont(const std::filesystem::path& path)
        {
            std::ifstream file(path, std::ios::binary | std::ios::ate);
            const auto size = file ? file.tellg() : std::streampos(-1);
            if (size <= 0 || static_cast<uint64_t>(size) > static_cast<uint64_t>(std::numeric_limits<FT_Long>::max()))
            {
                throw std::runtime_error("Cannot read font file or font file is too large.");
            }

            std::vector<std::byte> bytes(static_cast<size_t>(size));
            file.seekg(0);
            if (!file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
            {
                throw std::runtime_error("Cannot read font file contents.");
            }
            return bytes;
        }
    }

    struct FontFace::State
    {
        std::vector<std::byte> Bytes;
        FT_Library Library = nullptr;
        FT_Face Face = nullptr;
        std::unordered_map<uint64_t, std::shared_ptr<const GlyphOutline>> Outlines;

        ~State() noexcept
        {
            if (Face != nullptr)
            {
                FT_Done_Face(Face);
            }
            if (Library != nullptr)
            {
                FT_Done_FreeType(Library);
            }
        }
    };

    FontFace::FontFace(std::span<const std::byte> data)
    {
        if (data.empty() || data.size() > static_cast<size_t>(std::numeric_limits<FT_Long>::max()))
        {
            throw std::invalid_argument("Font data must be nonempty and fit FreeType's size limit.");
        }

        auto state = std::make_unique<State>();
        state->Bytes.assign(data.begin(), data.end());
        Check(FT_Init_FreeType(&state->Library), "Initialize FreeType");
        Check(FT_New_Memory_Face(state->Library, reinterpret_cast<const FT_Byte*>(state->Bytes.data()),
            static_cast<FT_Long>(state->Bytes.size()), 0, &state->Face), "Load font face");
        if (!FT_IS_SCALABLE(state->Face))
        {
            throw std::invalid_argument("An outline font is required.");
        }
        Check(FT_Select_Charmap(state->Face, FT_ENCODING_UNICODE), "Select Unicode character map");
        m_state = std::move(state);
    }

    FontFace::FontFace(const std::filesystem::path& path)
        : FontFace(ReadFont(path))
    {
    }

    FontFace::~FontFace() noexcept = default;

    bool FontFace::HasGlyph(char32_t codePoint) const noexcept
    {
        return FT_Get_Char_Index(m_state->Face, static_cast<FT_ULong>(codePoint)) != 0;
    }

    std::shared_ptr<const GlyphOutline> FontFace::GetOutline(char32_t codePoint)
    {
        if (codePoint > 0x10ffff || (codePoint >= 0xd800 && codePoint <= 0xdfff))
        {
            throw std::invalid_argument("A Unicode scalar is required.");
        }
        auto face = m_state->Face;
        const auto index = FT_Get_Char_Index(face, static_cast<FT_ULong>(codePoint));
        if (index == 0)
        {
            throw std::invalid_argument("The font does not contain this code point.");
        }
        if (const auto found = m_state->Outlines.find(index); found != m_state->Outlines.end())
        {
            return found->second;
        }

        Check(FT_Load_Glyph(face, index, FT_LOAD_NO_SCALE | FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP), "Load outline");
        if (face->glyph->format != FT_GLYPH_FORMAT_OUTLINE)
        {
            throw std::invalid_argument("An outline glyph is required.");
        }
        auto outline = BuildGlyphOutline(face, index);
        m_state->Outlines.emplace(index, outline);
        return outline;
    }

    std::shared_ptr<const GlyphOutline> FontFace::GetHintedOutline(char32_t codePoint, uint32_t pixelHeight)
    {
        if (codePoint > 0x10ffff || (codePoint >= 0xd800 && codePoint <= 0xdfff) ||
            pixelHeight == 0 || pixelHeight > 4096)
        {
            throw std::invalid_argument("A Unicode scalar and pixel height in [1, 4096] are required.");
        }

        auto face = m_state->Face;
        const auto index = FT_Get_Char_Index(face, static_cast<FT_ULong>(codePoint));
        if (index == 0)
        {
            throw std::invalid_argument("The font does not contain this code point.");
        }
        const uint64_t key = (static_cast<uint64_t>(pixelHeight) << 32) | index;
        if (const auto found = m_state->Outlines.find(key); found != m_state->Outlines.end())
        {
            return found->second;
        }

        Check(FT_Set_Pixel_Sizes(face, 0, pixelHeight), "Set hinted outline size");
        Check(FT_Load_Glyph(face, index, FT_LOAD_NO_BITMAP | FT_LOAD_FORCE_AUTOHINT | FT_LOAD_TARGET_NORMAL), "Load hinted outline");
        if (face->glyph->format != FT_GLYPH_FORMAT_OUTLINE)
        {
            throw std::invalid_argument("An outline glyph is required.");
        }
        auto outline = BuildGlyphOutline(face, index, pixelHeight);
        m_state->Outlines.emplace(key, outline);
        return outline;
    }

    void FontFace::ClearOutlineCache() noexcept
    {
        m_state->Outlines.clear();
    }

    FontMetrics FontFace::GetMetrics() const noexcept
    {
        const auto face = m_state->Face;
        const float units = static_cast<float>(face->units_per_EM);
        return FontMetrics
        {
            .Ascender = static_cast<float>(face->ascender) / units,
            .Descender = static_cast<float>(face->descender) / units,
            .LineHeight = static_cast<float>(face->height) / units,
        };
    }

    float FontFace::GetKerning(uint32_t leftGlyphIndex, uint32_t rightGlyphIndex) const
    {
        const auto face = m_state->Face;
        if (leftGlyphIndex >= static_cast<uint64_t>(face->num_glyphs) ||
            rightGlyphIndex >= static_cast<uint64_t>(face->num_glyphs))
        {
            throw std::invalid_argument("Kerning glyph indices must belong to this font face.");
        }
        FT_Vector adjustment
        {
        };
        Check(FT_Get_Kerning(face, leftGlyphIndex, rightGlyphIndex, FT_KERNING_UNSCALED, &adjustment),
            "Read glyph kerning");
        return static_cast<float>(adjustment.x) / static_cast<float>(face->units_per_EM);
    }

    GlyphBitmap FontFace::Rasterize(char32_t codePoint, uint32_t pixelHeight)
    {
        if (codePoint > 0x10ffff || (codePoint >= 0xd800 && codePoint <= 0xdfff) ||
            pixelHeight == 0 || pixelHeight > 4096)
        {
            throw std::invalid_argument("A Unicode scalar and pixel height in [1, 4096] are required.");
        }

        auto face = m_state->Face;
        const auto index = FT_Get_Char_Index(face, static_cast<FT_ULong>(codePoint));
        if (index == 0)
        {
            throw std::invalid_argument("The font does not contain this code point.");
        }
        Check(FT_Set_Pixel_Sizes(face, 0, pixelHeight), "Set font pixel size");
        Check(FT_Load_Glyph(face, index, FT_LOAD_DEFAULT | FT_LOAD_NO_BITMAP), "Load glyph");
        Check(FT_Render_Glyph(face->glyph, FT_RENDER_MODE_NORMAL), "Render glyph");
        const auto& bitmap = face->glyph->bitmap;
        if (bitmap.width != 0 && bitmap.rows != 0 && bitmap.pixel_mode != FT_PIXEL_MODE_GRAY)
        {
            throw std::runtime_error("Only grayscale outline glyphs are supported.");
        }

        GlyphBitmap result
        {
            .GlyphIndex = index,
            .Width = bitmap.width,
            .Height = bitmap.rows,
            .BearingX = face->glyph->bitmap_left,
            .BearingY = face->glyph->bitmap_top,
            .AdvanceX = static_cast<float>(face->glyph->advance.x) / 64.0f,
            .Coverage = std::vector<std::byte>(static_cast<size_t>(bitmap.width) * bitmap.rows),
        };
        for (uint32_t row = 0; row < result.Height && result.Width != 0; ++row)
        {
            const auto* source = bitmap.buffer + static_cast<ptrdiff_t>(row) * bitmap.pitch;
            std::memcpy(result.Coverage.data() + static_cast<size_t>(row) * result.Width, source, result.Width);
        }
        return result;
    }
}
