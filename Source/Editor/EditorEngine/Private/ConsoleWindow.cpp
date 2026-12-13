#include "ConsoleWindow.h"
#include <algorithm>
#include <cmath>

namespace libe
{
    namespace
    {
        constexpr float kToolbar = 32;
        constexpr float kRow = 24;
        constexpr float kLine = 19;
        using Color = std::array<float, 4>;
        constexpr Color kLevelColors[] =
        {
            {
                0.16f, 0.57f, 0.90f, 1,
            },
            {
                1.00f, 0.55f, 0.08f, 1,
            },
            {
                0.99f, 0.16f, 0.15f, 1,
            },
        };
        constexpr const char16_t* kLevels[] =
        {
            u"Info", u"Warn", u"Error",
        };
        constexpr Color kPanel
        {
            0.022f, 0.026f, 0.035f, 1,
        };
        constexpr Color kRaised
        {
            0.052f, 0.062f, 0.081f, 1,
        };
        constexpr Color kSelected
        {
            0.04f, 0.14f, 0.26f, 1,
        };

        String OneLine(std::u16string_view text)
        {
            const auto end = std::min<std::size_t>(text.find_first_of(u"\r\n"), 512);
            return end < text.size() ? String::Format(u"{}...", text.substr(0, end)) : String(text);
        }
    }

    ConsoleWindow::ConsoleWindow(std::shared_ptr<FontFace> font, std::span<const std::shared_ptr<FontFace>> fallback)
        : m_font(std::move(font))
        , m_fallback(fallback.begin(), fallback.end())
        , m_label(MakeShared<TextBlock>(String(), m_font, 13.0f, Color
        {
            0.82f, 0.86f, 0.93f, 1,
        }, fallback))
    {
    }

    void ConsoleWindow::Refresh()
    {
        if (m_seen != detail::LatestLogSequence())
        {
            const auto first = FirstRow();
            const auto anchor = !m_follow && first < m_rows.size() ? m_entries[m_rows[first].Index].Sequence : 0;
            m_entries = detail::ReadLogAfter(m_cleared);
            m_seen = m_entries.empty() ? m_cleared : m_entries.back().Sequence;
            Rebuild();
            if (anchor)
            {
                const auto row = std::ranges::lower_bound(m_rows, anchor, {}, [&](const Row& item)
                {
                    return m_entries[item.Index].Sequence;
                });
                m_first = static_cast<std::size_t>(row - m_rows.begin());
            }
        }
    }

    void ConsoleWindow::Rebuild()
    {
        m_rows.clear();
        m_counts.fill(0);
        bool selected = false;
        for (std::size_t index = 0; index < m_entries.size(); ++index)
        {
            const auto& entry = m_entries[index];
            const auto level = static_cast<std::size_t>(entry.Level);
            ++m_counts[level];
            if (!m_enabled[level])
            {
                continue;
            }
            if (m_collapse && !m_rows.empty())
            {
                auto& row = m_rows.back();
                const auto& previous = m_entries[row.Index];
                if (previous.Level == entry.Level && previous.Category == entry.Category &&
                    previous.Message == entry.Message)
                {
                    ++row.Count;
                    continue;
                }
            }
            selected |= entry.Sequence == m_selected;
            m_rows.push_back(Row
            {
                index, 1,
            });
        }
        if (!selected)
        {
            m_selected = 0;
            m_lines.clear();
        }
        m_first = FirstRow();
        InvalidatePaint();
    }

    float ConsoleWindow::DetailTop() const
    {
        const float height = GetGeometry().LocalSize.Height;
        return m_selected ? std::max(kToolbar + kRow, height - std::min(140.0f, height * 0.38f)) : height;
    }

    std::size_t ConsoleWindow::DetailCapacity() const
    {
        const float available = GetGeometry().LocalSize.Height - DetailTop() - 2;
        return static_cast<std::size_t>(std::max(1.0f, available / kLine));
    }

    std::size_t ConsoleWindow::Capacity() const
    {
        return static_cast<std::size_t>(std::max(0.0f, DetailTop() - kToolbar) / kRow);
    }

    std::size_t ConsoleWindow::FirstRow() const
    {
        const auto last = m_rows.size() - std::min(Capacity(), m_rows.size());
        return m_follow ? last : std::min(last, m_first);
    }

    void ConsoleWindow::Click(float x, float y)
    {
        const auto point = GetGeometry().RootToLocal(SlatePoint
        {
            x, y,
        });
        if (point.Y < kToolbar)
        {
            const auto button = static_cast<std::size_t>(point.X * 5 / GetGeometry().LocalSize.Width);
            if (button == 0)
            {
                m_seen = m_cleared = detail::LatestLogSequence();
                m_entries.clear();
            }
            else if (button == 1)
            {
                m_collapse = !m_collapse;
            }
            else if (button < 5)
            {
                m_enabled[button - 2] = !m_enabled[button - 2];
            }
            m_follow = true;
            Rebuild();
            return;
        }

        if (point.Y < DetailTop())
        {
            const auto offset = static_cast<std::size_t>((point.Y - kToolbar) / kRow);
            const auto index = FirstRow() + offset;
            if (offset < Capacity() && index < m_rows.size())
            {
                const auto id = m_entries[m_rows[index].Index].Sequence;
                m_selected = id == m_selected ? 0 : id;
                m_lines.clear();
                m_topLine = 0;
                if (m_selected && index < FirstRow())
                {
                    m_follow = false;
                    m_first = index;
                }
                InvalidatePaint();
            }
        }
    }

    bool ConsoleWindow::OnPointerWheel(float, float y, float, float vertical, bool isPrecise)
    {
        const auto rows = static_cast<std::size_t>(std::clamp(
            std::ceil(std::abs(vertical) * (isPrecise ? 1 / kRow : 3)), 1.0f, 32.0f));
        const auto scroll = [&](std::size_t start, std::size_t last)
        {
            return vertical > 0 ? start - std::min(start, rows) : std::min(start + rows, last);
        };
        if (vertical == 0)
        {
            return false;
        }
        if (m_selected && y >= DetailTop())
        {
            const auto lines = DetailCapacity();
            m_topLine = scroll(m_topLine, m_lines.size() - std::min(lines, m_lines.size()));
        }
        else
        {
            const auto last = m_rows.size() - std::min(Capacity(), m_rows.size());
            m_first = scroll(FirstRow(), last);
            m_follow = m_first == last;
        }
        InvalidatePaint();
        return true;
    }

    void ConsoleWindow::WrapDetail(float width) const
    {
        if (!m_lines.empty() && width == m_wrapWidth)
        {
            return;
        }
        m_wrapWidth = width;
        m_topLine = 0;
        m_lines.clear();
        const auto entry = std::ranges::find(m_entries, m_selected, &detail::LogEntry::Sequence);
        if (entry == m_entries.end())
        {
            return;
        }
        // Keep the cost of selecting an unusually large diagnostic bounded.
        const auto preview = [](const String& value)
        {
            constexpr std::size_t kLimit = 8192;
            return value.Length() > kLimit ? String::Format(u"{}... (see log file)", value.View().substr(0, kLimit)) : value;
        };
        const auto text = TextBlock::ReplaceUnsupportedGlyphs(String::Format(u"{}Z  {}  [{}]  {}",
            entry->Time, kLevels[static_cast<unsigned>(entry->Level)], preview(entry->Category),
            preview(entry->Message)), *m_font, m_fallback);
        auto remaining = text.View();
        while (!remaining.empty())
        {
            std::size_t count = std::min({remaining.size(), remaining.find_first_of(u"\r\n"),
                static_cast<std::size_t>(width / 6) + 1});
            while (count > 0)
            {
                if (remaining[count - 1] >= 0xd800 && remaining[count - 1] <= 0xdbff)
                {
                    count = count == 1 ? 2 : count - 1;
                }
                m_label->SetText(String(remaining.substr(0, count)));
                if (m_label->GetSize()[0] <= width || count <= 2)
                {
                    break;
                }
                count = std::clamp<std::size_t>(static_cast<std::size_t>(
                    static_cast<float>(count) * width / m_label->GetSize()[0]), 1, count - 1);
            }
            if (count < remaining.size() && remaining[count] != u'\r' && remaining[count] != u'\n')
            {
                const auto separator = remaining.substr(0, count).find_last_of(u" /\\");
                if (separator != std::u16string_view::npos && separator >= count / 2)
                {
                    count = separator + 1;
                }
            }
            m_lines.emplace_back(remaining.substr(0, count));
            remaining.remove_prefix(count);
            if (remaining.starts_with(u"\r\n"))
            {
                remaining.remove_prefix(2);
            }
            else if (remaining.starts_with(u'\n') || remaining.starts_with(u'\r'))
            {
                remaining.remove_prefix(1);
            }
        }
    }

    void ConsoleWindow::PaintContent(SlatePaintContext& context) const
    {
        const auto& geometry = GetGeometry();
        const auto [width, height] = geometry.LocalSize;
        const auto fill = [&](float x, float y, float w, float h, const Color& color)
        {
            context.AddRect(geometry, SlateRect
            {
                x, y, w, h,
            }, SlateColorRect
            {
                .X = 0,
                .Y = 0,
                .Width = 0,
                .Height = 0,
                .Color = color,
            });
        };
        const auto label = [&](float x, float y, float w, const String& text, float opacity = 1.0f)
        {
            const auto area = geometry.MakeChild(SlateRect
            {
                x, y, w, kLine,
            });
            auto clip = context.WithClip(area.GetVisibleBounds()).WithOpacity(opacity);
            m_label->SetText(TextBlock::ReplaceUnsupportedGlyphs(text, *m_font, m_fallback));
            m_label->Paint(clip, area);
        };

        const auto scrollbar = [&](float top, float track, std::size_t first, std::size_t visible, std::size_t total)
        {
            if (visible && total > visible)
            {
                const float thumb = std::max(6.0f, track * static_cast<float>(visible) / static_cast<float>(total));
                const float position = static_cast<float>(first) / static_cast<float>(total - visible);
                fill(width - 4, top + position * (track - thumb), 3, thumb, kLevelColors[0]);
            }
        };

        fill(0, 0, width, height, kPanel);
        const float button = width / 5;
        fill(0, 0, button - 1, kToolbar - 2, kRaised);
        label(6, 6, button - 7, String(button < 43 ? u"Clr" : u"Clear"));
        fill(button, 0, button - 1, kToolbar - 2, m_collapse ? kSelected : kRaised);
        label(button + 5, 6, button - 6, String(button < 65 ? u"Fold" : u"Collapse"));
        for (std::size_t i = 0; i < m_enabled.size(); ++i)
        {
            const float x = button * (2 + static_cast<float>(i));
            fill(x, 0, button - 1, kToolbar - 2, m_enabled[i] ? kRaised : kPanel);
            if (m_enabled[i])
            {
                fill(x, kToolbar - 4, button - 1, 2, kLevelColors[i]);
            }
            const auto title = button >= 84 || (button >= 58 && m_counts[i] < 10)
                ? String::Format(u"{} {}", kLevels[i], m_counts[i]) : String::Format(u"{} {}", kLevels[i][0], m_counts[i]);
            label(x + 5, 6, button - 6, title, m_enabled[i] ? 1.0f : 0.45f);
        }

        const auto first = FirstRow();
        const auto end = std::min(first + Capacity(), m_rows.size());
        if (m_rows.empty())
        {
            label(9, kToolbar + 4, width - 12, String(m_entries.empty() ? u"No messages" : u"No matching messages"), 0.65f);
        }
        for (auto index = first; index < end; ++index)
        {
            const float y = kToolbar + static_cast<float>(index - first) * kRow;
            const auto& row = m_rows[index];
            const auto& entry = m_entries[row.Index];
            const auto level = static_cast<unsigned>(entry.Level);
            if (entry.Sequence == m_selected)
            {
                fill(0, y, width, kRow, kSelected);
            }
            else if (index % 2)
            {
                fill(0, y, width, kRow, Color
                {
                    0.032f, 0.037f, 0.050f, 1,
                });
            }
            fill(4, y + 5, 3, kRow - 10, kLevelColors[level]);
            float left = 13;
            if (width >= 480)
            {
                label(left, y + 2, 86, entry.Time, 0.65f);
                left += 90;
            }
            if (row.Count > 1)
            {
                label(left, y + 2, 44, String::Format(u"x{}", row.Count));
                left += 46;
            }
            label(left, y + 2, width - left - 6, String::Format(u"[{}] {}", OneLine(entry.Category), OneLine(entry.Message)));
        }
        scrollbar(kToolbar, DetailTop() - kToolbar, first, Capacity(), m_rows.size());
        if (m_selected && width > 32 && DetailTop() < height)
        {
            const auto top = DetailTop();
            fill(0, top, width, height - top, kRaised);
            WrapDetail(width - 16);
            const auto lines = DetailCapacity();
            scrollbar(top, height - top, m_topLine, lines, m_lines.size());
            float y = top + 2;
            for (auto i = m_topLine; i < m_lines.size() && i < m_topLine + lines; ++i, y += kLine)
            {
                label(8, y, width - 12, m_lines[i]);
            }
        }
    }
}
