#include "TextBox.h"

#include <utility>

namespace libe
{
    TextBox::TextBox(std::shared_ptr<FontFace> font, String placeholder, std::size_t maxUnits,
        std::span<const std::shared_ptr<FontFace>> fallbackFonts)
        : m_font(std::move(font))
        , m_fallbackFonts(fallbackFonts.begin(), fallbackFonts.end())
        , m_placeholder(std::move(placeholder))
        , m_maxUnits(maxUnits)
        , m_label(MakeShared<TextBlock>(m_placeholder, m_font, 15.0f, std::array
        {
            0.71f, 0.77f, 0.85f, 1.0f,
        }, m_fallbackFonts))
    {
    }

    bool TextBox::Insert(char32_t scalar)
    {
        if (scalar < 0x20 || (scalar >= 0x7f && scalar <= 0x9f) ||
            (scalar >= 0xd800 && scalar <= 0xdfff) || scalar > 0x10ffff ||
            m_text.size() + (scalar > 0xffff ? 2 : 1) > m_maxUnits)
        {
            return false;
        }

        if (scalar > 0xffff)
        {
            scalar -= 0x10000;
            m_text.push_back(static_cast<char16_t>(0xd800 + (scalar >> 10)));
            scalar = 0xdc00 + (scalar & 0x3ff);
        }
        m_text.push_back(static_cast<char16_t>(scalar));
        InvalidatePaint();
        return true;
    }

    bool TextBox::Backspace() noexcept
    {
        if (m_text.empty())
        {
            return false;
        }

        InvalidatePaint();
        const auto last = m_text.back();
        m_text.pop_back();
        if (last >= 0xdc00 && last <= 0xdfff)
        {
            m_text.pop_back();
        }
        return true;
    }

    bool TextBox::Clear() noexcept
    {
        const bool changed = !m_text.empty();
        m_text.clear();
        if (changed)
        {
            InvalidatePaint();
        }
        return changed;
    }

    std::u16string_view TextBox::GetText() const noexcept
    {
        return m_text;
    }

    bool TextBox::SetComposition(std::u16string_view composition)
    {
        if (m_composition == composition)
        {
            return false;
        }
        m_composition = composition;
        InvalidatePaint();
        return true;
    }

    void TextBox::ClearComposition() noexcept
    {
        if (!m_composition.empty())
        {
            m_composition.clear();
            InvalidatePaint();
        }
    }

    void TextBox::Paint(SlatePaintContext& context) const
    {
        GetLabel().Paint(context, GetGeometry().MakeChild(SlateRect
        {
            5, 3, GetGeometry().LocalSize.Width, GetGeometry().LocalSize.Height,
        }));
    }

    const TextBlock& TextBox::GetLabel() const
    {
        m_label->SetText(m_text.empty() && m_composition.empty() ? m_placeholder :
            TextBlock::ReplaceUnsupportedGlyphs(String(m_text + m_composition), *m_font, m_fallbackFonts));
        return *m_label;
    }
}
