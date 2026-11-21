#include "TextBlock.h"
#include "FontFace.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace libe
{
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

    TextBlock::TextBlock(String text, FontFace& font, float pixelHeight, const std::array<float, 4>& color)
        : m_text(std::move(text)), m_pixelHeight(pixelHeight), m_color(color)
    {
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
        if (m_text.IsEmpty())
        {
            return;
        }

        const auto metrics = font.GetMetrics();
        const double lineHeight = std::max(metrics.LineHeight, metrics.Ascender - metrics.Descender) *
            static_cast<double>(pixelHeight);
        const double ascender = metrics.Ascender * static_cast<double>(pixelHeight);
        double penX = 0;
        double lineTop = 0;
        double maxWidth = 0;
        uint32_t previousGlyph = 0;
        const auto view = m_text.View();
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
                lineTop += lineHeight;
                previousGlyph = 0;
            }
            else if (scalar == U'\t')
            {
                const double tabWidth = font.GetOutline(U' ')->AdvanceX * static_cast<double>(pixelHeight) * 4;
                if (tabWidth <= 0)
                {
                    throw std::invalid_argument("Tab layout requires a positive space advance.");
                }
                penX = (std::floor(penX / tabWidth) + 1) * tabWidth;
                previousGlyph = 0;
            }
            else
            {
                const auto outline = font.GetOutline(scalar);
                if (previousGlyph != 0)
                {
                    penX += font.GetKerning(previousGlyph, outline->GlyphIndex) * static_cast<double>(pixelHeight);
                }
                if (!outline->Curves.empty())
                {
                    m_glyphs.push_back(PositionedGlyph
                    {
                        .Outline = outline,
                        .X = penX,
                        .Baseline = lineTop + ascender,
                    });
                }
                penX += outline->AdvanceX * static_cast<double>(pixelHeight);
                previousGlyph = outline->GlyphIndex;
            }

            constexpr double kMaxExtent = std::numeric_limits<int32_t>::max();
            if (!std::isfinite(penX) || std::abs(penX) > kMaxExtent || lineTop + lineHeight > kMaxExtent)
            {
                throw std::length_error("Text layout exceeds the supported coordinate range.");
            }
            maxWidth = std::max(maxWidth, penX);
        }
        m_size = std::array<float, 2>
        {
            static_cast<float>(maxWidth), static_cast<float>(lineTop + lineHeight),
        };
    }

    const String& TextBlock::GetText() const noexcept
    {
        return m_text;
    }

    std::array<float, 2> TextBlock::GetSize() const noexcept
    {
        return m_size;
    }

    std::vector<SlateColorRect> TextBlock::Paint(int32_t x, int32_t y) const
    {
        std::vector<SlateColorRect> rectangles;
        rectangles.reserve(m_glyphs.size());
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
            rectangles.push_back(SlateColorRect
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
        return rectangles;
    }
}
