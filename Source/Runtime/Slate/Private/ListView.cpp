#include "ListView.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace libe
{
    ListView::ListView(std::shared_ptr<FontFace> font, std::span<const std::shared_ptr<FontFace>> fallbackFonts)
        : m_font(std::move(font))
        , m_fallbackFonts(fallbackFonts.begin(), fallbackFonts.end())
    {
    }

    void ListView::SetRows(std::vector<Row> rows)
    {
        m_rows = std::move(rows);
        m_selected.reset();
        m_first = std::min(m_first, GetLastScrollPosition());
    }

    void ListView::SetSelectedRow(std::optional<std::size_t> row) noexcept
    {
        m_selected = row;
    }

    void ListView::ScrollToStart() noexcept
    {
        m_first = 0;
    }

    void ListView::RevealRow(std::size_t row) noexcept
    {
        const auto capacity = std::max<std::size_t>(1, GetCapacity());
        if (row < m_first)
        {
            m_first = row;
        }
        else if (row - m_first >= capacity)
        {
            m_first = row - capacity + 1;
        }
    }

    bool ListView::Scroll(float vertical) noexcept
    {
        if (vertical == 0.0f || GetCapacity() == 0)
        {
            return false;
        }

        const auto before = m_first;
        const auto rows = static_cast<std::size_t>(std::clamp(std::ceil(std::abs(vertical) * 3), 1.0f, 32.0f));
        m_first = vertical > 0 ? m_first - std::min(rows, m_first) : std::min(m_first + rows, GetLastScrollPosition());
        return m_first != before;
    }

    std::optional<std::size_t> ListView::HitTest(float x, float y) const noexcept
    {
        const auto bounds = GetBounds();
        if (bounds.Contains(x, y))
        {
            const auto offset = static_cast<std::size_t>((y - bounds.Y) / kRowHeight);
            if (offset < GetVisibleRowCount())
            {
                return m_first + offset;
            }
        }
        return std::nullopt;
    }

    std::optional<std::size_t> ListView::GetSelectedRow() const noexcept
    {
        return m_selected;
    }

    std::size_t ListView::GetFirstVisibleRow() const noexcept
    {
        return m_first;
    }

    std::size_t ListView::GetVisibleRowCount() const noexcept
    {
        return std::min(GetCapacity(), m_rows.size() - m_first);
    }

    std::size_t ListView::GetRowCount() const noexcept
    {
        return m_rows.size();
    }

    SlateRect ListView::GetRowBounds(std::size_t row) const noexcept
    {
        const auto bounds = GetBounds();
        return SlateRect
        {
            bounds.X, bounds.Y + static_cast<float>(row - m_first) * kRowHeight, bounds.Width, kRowHeight,
        };
    }

    float ListView::GetTextInset(std::size_t row) const noexcept
    {
        return m_rows[row].TextInset;
    }

    const TextBlock& ListView::GetLabel(std::size_t row)
    {
        const auto slot = row - m_first;
        if (slot >= m_labels.size())
        {
            m_labels.resize(slot + 1);
        }

        auto& label = m_labels[slot];
        const auto& text = m_rows[row].Text;
        if (!label)
        {
            constexpr std::array<float, 4> kTextColor
            {
                0.78f, 0.82f, 0.88f, 1.0f,
            };
            label = MakeShared<TextBlock>(text, m_font, 15.0f, kTextColor, m_fallbackFonts);
        }
        else
        {
            label->SetText(text);
        }
        return *label;
    }

    void ListView::ArrangeChildren(const SlateRect&) noexcept
    {
        m_first = std::min(m_first, GetLastScrollPosition());
    }

    std::size_t ListView::GetCapacity() const noexcept
    {
        return static_cast<std::size_t>(GetBounds().Height / kRowHeight);
    }

    std::size_t ListView::GetLastScrollPosition() const noexcept
    {
        return m_rows.size() - std::min(m_rows.size(), std::max<std::size_t>(1, GetCapacity()));
    }
}
