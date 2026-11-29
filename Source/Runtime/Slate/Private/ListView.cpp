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
        InvalidatePaint();
        m_rows = std::move(rows);
        m_selected.reset();
        m_first = std::min(m_first, GetLastScrollPosition());
    }

    void ListView::SetSelectedRow(std::optional<std::size_t> row) noexcept
    {
        if (m_selected != row)
        {
            m_selected = row;
            InvalidatePaint();
        }
    }

    void ListView::ScrollToStart() noexcept
    {
        if (m_first != 0)
        {
            m_first = 0;
            InvalidatePaint();
        }
    }

    void ListView::RevealRow(std::size_t row) noexcept
    {
        const auto before = m_first;
        const auto capacity = std::max<std::size_t>(1, GetCapacity());
        if (row < m_first)
        {
            m_first = row;
        }
        else if (row - m_first >= capacity)
        {
            m_first = row - capacity + 1;
        }
        if (m_first != before)
        {
            InvalidatePaint();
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
        if (m_first != before)
        {
            InvalidatePaint();
        }
        return m_first != before;
    }

    std::optional<std::size_t> ListView::HitTest(float x, float y) const noexcept
    {
        const auto local = GetGeometry().RootToLocal(SlatePoint
        {
            x, y,
        });
        if (ContainsPoint(x, y))
        {
            const auto offset = static_cast<std::size_t>(local.Y / kRowHeight);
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

    const TextBlock& ListView::GetLabel(std::size_t row) const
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

    void ListView::Paint(SlatePaintContext& context) const
    {
        const auto& geometry = GetGeometry();
        const auto visible = GetVisibleRowCount();
        const auto fill = [&](const SlateRect& rect, const std::array<float, 4>& color)
        {
            context.AddRect(geometry, rect, SlateColorRect
            {
                .Color = color,
            });
        };
        for (std::size_t slot = 0; slot < visible; ++slot)
        {
            const auto row = m_first + slot;
            const float top = static_cast<float>(slot) * kRowHeight;
            if (m_selected == row)
            {
                fill(SlateRect
                {
                    0, top, geometry.LocalSize.Width, kRowHeight,
                }, std::array<float, 4>
                {
                    0.045f, 0.13f, 0.24f, 1,
                });
                fill(SlateRect
                {
                    0, top, 2, kRowHeight,
                }, std::array<float, 4>
                {
                    0.15f, 0.42f, 0.72f, 1,
                });
            }
            const auto inset = GetTextInset(row);
            if (geometry.LocalSize.Width > inset + 4)
            {
                const auto rowGeometry = geometry.MakeChild(SlateRect
                {
                    0, top, geometry.LocalSize.Width - 4, kRowHeight,
                });
                auto labelGeometry = rowGeometry.MakeChild(SlateRect
                {
                    inset, 3, geometry.LocalSize.Width, kRowHeight,
                });
                GetLabel(row).Paint(context, labelGeometry);
            }
        }
        const auto total = GetRowCount();
        if (visible && visible < total && geometry.LocalSize.Width >= 3)
        {
            const float height = std::max(4.0f, std::floor(geometry.LocalSize.Height * visible / total));
            const float offset = std::floor((geometry.LocalSize.Height - height) * m_first / (total - visible));
            fill(SlateRect
            {
                geometry.LocalSize.Width - 3, offset, 3, height,
            }, std::array<float, 4>
            {
                0.18f, 0.18f, 0.18f, 1,
            });
        }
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
