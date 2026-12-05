#include "TextBlock.h"
#include "FontFace.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <stdexcept>
#include <utility>

namespace libe
{
    namespace
    {
        std::shared_ptr<FontFace> GetDefaultFont()
        {
            static constexpr uint8_t kFont[]
            {
#include <NotoSansRegular.inc>
            };
            static const auto font = std::make_shared<FontFace>(std::as_bytes(std::span(kFont)));
            return font;
        }
    }

    TextBlock::TextBlock()
        : TextBlock(String(), GetDefaultFont(), 24.0f, std::array<float, 4>
        {
            1, 1, 1, 1,
        })
    {
    }

    String TextBlock::GetScriptText() const
    {
        return GetText();
    }

    void TextBlock::SetTextValue(const ScriptText& text)
    {
        SetText(text.Value);
    }

    void TextBlock::AppendDraws(std::vector<SlateColorRect>& draws) const
    {
        const auto bounds = GetBounds();
        const auto content = Paint(static_cast<int32_t>(bounds.X), static_cast<int32_t>(bounds.Y));
        draws.insert(draws.end(), content.begin(), content.end());
    }

    namespace
    {
        char32_t ReadScalar(std::u16string_view text, size_t& index)
        {
            const char32_t first = text[index++];
            if (first >= 0xd800 && first <= 0xdbff)
            {
                if (index == text.size() || text[index] < 0xdc00 || text[index] > 0xdfff)
                {
                    throw std::invalid_argument("TextBlock requires well-formed UTF-16.");
                }
                return 0x10000 + ((first - 0xd800) << 10) + (text[index++] - 0xdc00);
            }
            if (first >= 0xdc00 && first <= 0xdfff)
            {
                throw std::invalid_argument("TextBlock requires well-formed UTF-16.");
            }
            return first;
        }
    }

    TextBlock::TextBlock(String text, std::shared_ptr<FontFace> font, float pixelHeight,
        const std::array<float, 4>& color, std::span<const std::shared_ptr<FontFace>> fallbackFonts)
        : m_font(std::move(font)), m_lineHeight(0), m_ascender(0),
          m_fallbackFonts(fallbackFonts.begin(), fallbackFonts.end()),
          m_pixelHeight(pixelHeight), m_color(color)
    {
        if (!m_font)
        {
            throw std::invalid_argument("TextBlock requires a font.");
        }
        if (!std::isfinite(pixelHeight) || pixelHeight <= 0 || pixelHeight > 4096)
        {
            throw std::invalid_argument("Text pixel height must be in (0, 4096].");
        }
        for (const float channel : color)
        {
            if (!std::isfinite(channel))
            {
                throw std::invalid_argument("Text color must be finite.");
            }
        }
        const auto metrics = m_font->GetMetrics();
        m_lineHeight = std::max(metrics.LineHeight, metrics.Ascender - metrics.Descender) *
            static_cast<double>(pixelHeight);
        m_ascender = metrics.Ascender * static_cast<double>(pixelHeight);
        SetText(std::move(text));
    }

    const TextBlock::ResolvedGlyph& TextBlock::GetGlyph(char32_t scalar)
    {
        const auto found = m_outlines.find(scalar);
        if (found != m_outlines.end())
        {
            return found->second;
        }
        auto* face = m_font.get();
        if (!m_fallbackFonts.empty() && !face->HasGlyph(scalar))
        {
            const auto fallback = std::ranges::find_if(m_fallbackFonts, [scalar](const auto& candidate)
            {
                return candidate->HasGlyph(scalar);
            });
            if (fallback != m_fallbackFonts.end())
            {
                face = fallback->get();
            }
        }
        return m_outlines.emplace(scalar, ResolvedGlyph{face->GetOutline(scalar), face}).first->second;
    }

    double TextBlock::GetKerning(uint32_t left, uint32_t right)
    {
        const uint64_t key = (static_cast<uint64_t>(left) << 32) | right;
        const auto found = m_kerning.find(key);
        if (found != m_kerning.end())
        {
            return found->second;
        }
        const double adjustment = m_font->GetKerning(left, right) * static_cast<double>(m_pixelHeight);
        m_kerning.emplace(key, adjustment);
        return adjustment;
    }

    String TextBlock::ReplaceUnsupportedGlyphs(const String& text, const FontFace& font,
        std::span<const std::shared_ptr<FontFace>> fallbackFonts)
    {
        const auto units = text.View();
        std::optional<std::u16string> display;
        for (std::size_t index = 0; index < units.size();)
        {
            const auto first = index;
            char32_t scalar = units[index++];
            if (scalar >= 0xd800 && scalar <= 0xdbff && index < units.size() &&
                units[index] >= 0xdc00 && units[index] <= 0xdfff)
            {
                scalar = 0x10000 + ((scalar - 0xd800) << 10) + (units[index++] - 0xdc00);
            }
            const bool isLayoutControl = scalar == U'\r' || scalar == U'\n' || scalar == U'\t';
            const bool isPrintableAscii = scalar >= 0x20 && scalar <= 0x7e;
            const bool replace = !isLayoutControl && !isPrintableAscii && (scalar < 0xa0 ||
                (scalar >= 0xd800 && scalar <= 0xdfff) ||
                (!font.HasGlyph(scalar) && std::ranges::none_of(fallbackFonts, [scalar](const auto& fallback)
                {
                    return fallback->HasGlyph(scalar);
                })));
            if (replace)
            {
                if (!display)
                {
                    display.emplace(units.substr(0, first));
                }
                display->push_back(u'?');
            }
            else if (display)
            {
                display->append(units.substr(first, index - first));
            }
        }
        return display ? String(*display) : text;
    }

    void TextBlock::SetText(String text)
    {
        if (text == m_text)
        {
            return;
        }

        // Commit only after successful validation/layout; failed edits preserve the display.
        auto& glyphs = m_layoutScratch;
        glyphs.clear();
        glyphs.reserve(text.View().size());
        double penX = 0;
        double lineTop = 0;
        double maxWidth = 0;
        uint32_t previousGlyph = 0;
        const auto view = text.View();
        for (size_t index = 0; index < view.size();)
        {
            const auto scalar = ReadScalar(view, index);
            if (scalar == U'\r' || scalar == U'\n')
            {
                if (scalar == U'\r' && index < view.size() && view[index] == u'\n')
                {
                    ++index;
                }
                maxWidth = std::max(maxWidth, penX);
                penX = 0;
                lineTop += m_lineHeight;
                previousGlyph = 0;
            }
            else if (scalar == U'\t')
            {
                const double tabWidth = GetGlyph(U' ').Outline->AdvanceX * static_cast<double>(m_pixelHeight) * 4;
                if (tabWidth <= 0)
                {
                    throw std::invalid_argument("Tab layout requires a positive space advance.");
                }
                penX = (std::floor(penX / tabWidth) + 1) * tabWidth;
                previousGlyph = 0;
            }
            else
            {
                const auto& glyph = GetGlyph(scalar);
                const auto& outline = glyph.Outline;
                const bool isPrimary = glyph.Face == m_font.get();
                if (isPrimary && previousGlyph != 0)
                {
                    penX += GetKerning(previousGlyph, outline->GlyphIndex);
                }
                if (!outline->Curves.empty())
                {
                    glyphs.push_back(PositionedGlyph
                    {
                        .Outline = outline,
                        .X = penX,
                        .Baseline = lineTop + m_ascender,
                    });
                }
                penX += outline->AdvanceX * static_cast<double>(m_pixelHeight);
                previousGlyph = isPrimary ? outline->GlyphIndex : 0;
            }

            constexpr double kMaxExtent = std::numeric_limits<int32_t>::max();
            if (!std::isfinite(penX) || std::abs(penX) > kMaxExtent || lineTop + m_lineHeight > kMaxExtent)
            {
                throw std::length_error("Text layout exceeds the supported coordinate range.");
            }
            maxWidth = std::max(maxWidth, penX);
        }
        InvalidateLayout();
        m_text = std::move(text);
        m_glyphs.swap(glyphs);
        glyphs.clear();
        m_paint.clear();
        m_paintValid = false;
        m_size = std::array<float, 2>
        {
            static_cast<float>(maxWidth), static_cast<float>(view.empty() ? 0 : lineTop + m_lineHeight),
        };
    }

    const String& TextBlock::GetText() const noexcept
    {
        return m_text;
    }

    SlateSize TextBlock::MeasureContent() noexcept
    {
        return SlateSize
        {
            m_size[0], m_size[1],
        };
    }

    std::array<float, 2> TextBlock::GetSize() const noexcept
    {
        return m_size;
    }

    void TextBlock::Paint(SlatePaintContext& context) const
    {
        Paint(context, GetGeometry());
    }

    void TextBlock::Paint(SlatePaintContext& context, const SlateGeometry& geometry) const
    {
        for (const auto& glyph : m_glyphs)
        {
            const auto& bounds = glyph.Outline->Bounds;
            const double left = std::floor((glyph.X + bounds[0] * m_pixelHeight) * geometry.Scale) - 1;
            const double top = std::floor((glyph.Baseline + bounds[1] * m_pixelHeight) * geometry.Scale) - 1;
            const double right = std::ceil((glyph.X + bounds[2] * m_pixelHeight) * geometry.Scale) + 1;
            const double bottom = std::ceil((glyph.Baseline + bounds[3] * m_pixelHeight) * geometry.Scale) + 1;
            const float scale = geometry.Scale;
            context.AddRect(geometry, SlateRect
            {
                static_cast<float>(left / scale), static_cast<float>(top / scale),
                static_cast<float>((right - left) / scale), static_cast<float>((bottom - top) / scale),
            }, SlateColorRect
            {
                .Color = m_color,
                .Outline = glyph.Outline,
                .SourceBounds =
                {
                    static_cast<float>((left / scale - glyph.X) / m_pixelHeight),
                    static_cast<float>((top / scale - glyph.Baseline) / m_pixelHeight),
                    static_cast<float>((right / scale - glyph.X) / m_pixelHeight),
                    static_cast<float>((bottom / scale - glyph.Baseline) / m_pixelHeight),
                },
            });
        }
    }

    std::span<const SlateColorRect> TextBlock::Paint(int32_t x, int32_t y) const
    {
        if (m_paintValid && x == m_paintX && y == m_paintY)
        {
            return m_paint;
        }

        m_paintValid = false;
        m_paint.clear();
        m_paint.reserve(m_glyphs.size());
        for (const auto& glyph : m_glyphs)
        {
            const double originX = x + glyph.X;
            const double baseline = y + glyph.Baseline;
            const auto& bounds = glyph.Outline->Bounds;
            // Round the final placement, not individual advances, retaining fractional spacing.
            constexpr double kMaxCoordinate = std::numeric_limits<int32_t>::max();
            const double left = std::clamp(std::floor(originX + bounds[0] * m_pixelHeight) - 1, 0.0, kMaxCoordinate);
            const double top = std::clamp(std::floor(baseline + bounds[1] * m_pixelHeight) - 1, 0.0, kMaxCoordinate);
            const double right = std::clamp(std::ceil(originX + bounds[2] * m_pixelHeight) + 1, 0.0, kMaxCoordinate);
            const double bottom = std::clamp(std::ceil(baseline + bounds[3] * m_pixelHeight) + 1, 0.0, kMaxCoordinate);
            if (right <= left || bottom <= top)
            {
                continue;
            }
            m_paint.push_back(SlateColorRect
            {
                .X = static_cast<uint32_t>(left),
                .Y = static_cast<uint32_t>(top),
                .Width = static_cast<uint32_t>(right - left),
                .Height = static_cast<uint32_t>(bottom - top),
                .Color = m_color,
                .Outline = glyph.Outline,
                .SourceBounds =
                {
                    static_cast<float>((left - originX) / m_pixelHeight),
                    static_cast<float>((top - baseline) / m_pixelHeight),
                    static_cast<float>((right - originX) / m_pixelHeight),
                    static_cast<float>((bottom - baseline) / m_pixelHeight),
                },
            });
        }
        m_paintX = x;
        m_paintY = y;
        m_paintValid = true;
        return m_paint;
    }
}
