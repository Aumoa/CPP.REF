#include "PropertiesEditor.h"
#include "EditorWorkspace.h"
#include "KeyboardState.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <string>
#include <type_traits>

namespace libe
{
    namespace
    {
        constexpr float kInset = 8;
        constexpr float kGap = 4;
        constexpr float kFieldHeight = 22;
        constexpr float kMinFieldWidth = 39;
        constexpr float kMinLabelWidth = 64;
        constexpr float kMaxLabelWidth = 144;

        template<class T>
        T OffsetNumber(T original, int64_t pixels, double step) noexcept
        {
            constexpr auto kMax = std::numeric_limits<T>::max();
            constexpr auto kMin = std::numeric_limits<T>::lowest();
            if constexpr (std::is_floating_point_v<T>)
            {
                const auto value = static_cast<double>(original) + static_cast<double>(pixels) * step;
                return static_cast<T>(std::clamp(value, static_cast<double>(kMin), static_cast<double>(kMax)));
            }
            else if constexpr (std::is_signed_v<T>)
            {
                if (pixels > 0 && original > kMax - pixels)
                {
                    return kMax;
                }
                if (pixels < 0 && original < kMin - pixels)
                {
                    return kMin;
                }
                return static_cast<T>(original + pixels);
            }
            else
            {
                const auto amount = static_cast<uint64_t>(pixels < 0 ? -pixels : pixels);
                if (pixels < 0)
                {
                    return amount > original ? T(0) : static_cast<T>(original - amount);
                }
                return amount > static_cast<uint64_t>(kMax - original) ? kMax : static_cast<T>(original + amount);
            }
        }

    }

    void PropertiesEditor::AddHeading(String label)
    {
        m_rows.push_back(Row
        {
            .Label = std::move(label),
            .Fields = {},
        });
        m_dirty = true;
    }

    void PropertiesEditor::AddRow(String label, std::vector<NumberField> fields)
    {
        m_maxFieldCount = std::max(m_maxFieldCount, fields.size());
        m_rows.push_back(Row
        {
            .Label = std::move(label),
            .Fields = std::move(fields),
        });
        m_dirty = true;
    }

    void PropertiesEditor::Observe(std::function<bool()> updateSnapshot)
    {
        m_observers.push_back(std::move(updateSnapshot));
    }

    void PropertiesEditor::Clear() noexcept
    {
        m_edit.reset();
        m_rows.clear();
        m_maxFieldCount = 0;
        m_observers.clear();
        m_dirty = true;
    }

    bool PropertiesEditor::IsFieldWritable(FieldIndex index) const
    {
        const auto& field = m_rows[index.Row].Fields[index.Column];
        return std::visit([](const auto& binding)
        {
            return static_cast<bool>(binding.Write);
        }, field.Binding);
    }

    void PropertiesEditor::BeginEdit(FieldIndex index, std::optional<int32_t> dragX)
    {
        if (!IsFieldWritable(index))
        {
            return;
        }

        const auto& field = m_rows[index.Row].Fields[index.Column];
        m_edit = Edit
        {
            .Index = index,
            .Original = std::visit([](const auto& binding) -> Number
            {
                return binding.Read();
            }, field.Binding),
            .RestoreValue = field.CaptureRestore ? field.CaptureRestore() : Restore(),
            .DragX = dragX,
            .LastX = dragX.value_or(0),
        };
        m_dirty = true;
    }

    bool PropertiesEditor::IsDragging() const noexcept
    {
        return m_edit && m_edit->DragX.has_value();
    }

    void PropertiesEditor::DragTo(int32_t x)
    {
        if (!IsDragging() || m_edit->LastX == x)
        {
            return;
        }

        m_edit->LastX = x;
        const auto pixels = static_cast<int64_t>(x) - *m_edit->DragX;
        const auto index = m_edit->Index;
        const auto step = m_rows[index.Row].Fields[index.Column].DragStep;
        const auto value = std::visit([pixels, step](auto original) -> Number
        {
            return OffsetNumber(original, pixels, step);
        }, m_edit->Original);
        WriteNumber(value);
    }

    void PropertiesEditor::FinishEdit(bool cancel)
    {
        if (!m_edit)
        {
            return;
        }

        if (cancel && m_edit->HasAppliedValue)
        {
            if (m_edit->RestoreValue)
            {
                m_edit->RestoreValue();
            }
            else
            {
                WriteNumber(m_edit->Original);
            }
        }

        m_edit.reset();
        m_dirty = true;
    }

    void PropertiesEditor::HandleKey(Key key)
    {
        if (IsDragging() && key != Key::Escape)
        {
            return;
        }

        switch (key)
        {
        case Key::Enter:
            FinishEdit(false);
            break;
        case Key::Escape:
            FinishEdit(true);
            break;
        case Key::Backspace:
            if (m_edit->Length != 0)
            {
                --m_edit->Length;
                ApplyNumber();
            }
            break;
        default:
            break;
        }
    }

    void PropertiesEditor::HandleText(char32_t codePoint)
    {
        if (IsDragging() || m_edit->Length == m_edit->Buffer.size() ||
            !((codePoint >= U'0' && codePoint <= U'9') || codePoint == U'.' || codePoint == U'-' ||
                codePoint == U'e' || codePoint == U'E' || codePoint == U'+'))
        {
            return;
        }

        m_edit->Buffer[m_edit->Length++] = static_cast<char>(codePoint);
        ApplyNumber();
    }

    std::size_t PropertiesEditor::GetRowCount() const noexcept
    {
        return m_rows.size();
    }

    std::size_t PropertiesEditor::GetFieldCount(std::size_t row) const noexcept
    {
        return m_rows[row].Fields.size();
    }

    SlateRect PropertiesEditor::RowLayout::GetField(std::size_t column, std::size_t count) const noexcept
    {
        check(column < count);
        const auto gaps = static_cast<float>(count - 1);
        const auto gap = std::min(kGap, Content.Width / static_cast<float>(count));
        const auto width = (Content.Width - gap * gaps) / static_cast<float>(count);
        const auto offset = (width + gap) * static_cast<float>(column);
        const auto left = std::round(Content.X + offset);
        const auto right = std::round(Content.X + offset + width);
        return SlateRect
        {
            left, Content.Y, right - left, Content.Height,
        };
    }

    PropertiesEditor::RowLayout PropertiesEditor::GetRowLayout(const SlateRect& bounds, std::size_t row) const noexcept
    {
        const auto left = std::round(bounds.X) + kInset;
        const auto width = std::max(0.0f, std::round(bounds.X + bounds.Width) - left - kInset);
        const auto count = static_cast<float>(m_maxFieldCount);
        const auto minContent = count * (kMinFieldWidth + kGap) - kGap;
        const bool stacked = m_maxFieldCount != 0 && width < kMinLabelWidth + kGap + minContent;
        const auto stride = kFieldHeight + kGap + (stacked ? kFieldHeight : 0);
        const auto top = std::round(bounds.Y) + kInset + static_cast<float>(row) * stride;
        if (GetFieldCount(row) == 0)
        {
            return RowLayout
            {
                .Label = {left, top, width, kFieldHeight},
                .Content = {},
            };
        }
        if (stacked)
        {
            return RowLayout
            {
                .Label = {left, top, width, kFieldHeight},
                .Content = {left, top + kFieldHeight, width, kFieldHeight},
            };
        }

        const auto labelWidth = std::floor(std::min(width - minContent - kGap,
            std::clamp(width * 0.34f, kMinLabelWidth, kMaxLabelWidth)));
        return RowLayout
        {
            .Label = {left, top, labelWidth, kFieldHeight},
            .Content = {left + labelWidth + kGap, top, width - labelWidth - kGap, kFieldHeight},
        };
    }

    PropertiesEditor::FieldLayout PropertiesEditor::GetFieldLayout(const RowLayout& row, FieldIndex index) const noexcept
    {
        const auto& fields = m_rows[index.Row].Fields;
        auto value = row.GetField(index.Column, fields.size());
        SlateRect label;
        if (fields[index.Column].Label)
        {
            const auto desired = static_cast<float>(fields[index.Column].Label.Length()) * 8 + 3;
            const auto width = std::floor(std::min(desired, value.Width * 0.4f));
            label = SlateRect
            {
                value.X, value.Y, width, value.Height,
            };
            value.X += width;
            value.Width -= width;
        }
        else if (fields.size() == 1)
        {
            label = row.Label;
        }
        return FieldLayout{label, value};
    }

    std::optional<PropertiesEditor::FieldHit> PropertiesEditor::GetFieldAt(
        const SlateRect& bounds, float x, float y) const noexcept
    {
        if (!bounds.Contains(x, y))
        {
            return {};
        }

        for (std::size_t row = 0; row < m_rows.size(); ++row)
        {
            const auto layout = GetRowLayout(bounds, row);
            const auto count = GetFieldCount(row);
            for (std::size_t column = 0; column < count; ++column)
            {
                const FieldIndex index{row, column};
                const auto field = GetFieldLayout(layout, index);
                if (field.Label.Contains(x, y))
                {
                    return FieldHit{index, true};
                }
                if (field.Value.Contains(x, y))
                {
                    return FieldHit{index, false};
                }
            }
        }
        return {};
    }

    std::optional<PropertiesEditor::FieldIndex> PropertiesEditor::GetEditedField() const noexcept
    {
        return m_edit ? std::optional(m_edit->Index) : std::nullopt;
    }

    bool PropertiesEditor::Refresh(EditorRegion& region)
    {
        bool changed = m_dirty;
        for (const auto& updateSnapshot : m_observers)
        {
            changed |= updateSnapshot();
        }
        if (!changed)
        {
            return false;
        }

        std::size_t textIndex = 0;
        for (std::size_t row = 0; row < m_rows.size(); ++row)
        {
            region.SetRow(textIndex++, m_rows[row].Label);
            const auto& fields = m_rows[row].Fields;
            for (std::size_t column = 0; column < fields.size(); ++column)
            {
                const auto& field = fields[column];
                region.SetRow(textIndex++, field.Label);
                if (m_edit && m_edit->Index == FieldIndex{row, column} && m_edit->HasTyped)
                {
                    const std::u16string input(m_edit->Buffer.begin(), m_edit->Buffer.begin() + m_edit->Length);
                    region.SetRow(textIndex++, String(input));
                }
                else
                {
                    const auto text = std::visit([](const auto& binding)
                    {
                        const auto value = binding.Read();
                        if constexpr (std::is_floating_point_v<decltype(binding.Read())>)
                        {
                            return String::Format(u"{:.6g}", value);
                        }
                        else
                        {
                            return String::Format(u"{}", +value);
                        }
                    }, field.Binding);
                    region.SetRow(textIndex++, text);
                }
            }
        }

        m_dirty = false;
        return true;
    }

    void PropertiesEditor::ApplyNumber()
    {
        const auto* first = m_edit->Buffer.data();
        const auto* last = first + m_edit->Length;
        if (first != last && *first == '+' && first + 1 != last && first[1] != '-')
        {
            ++first;
        }

        const auto index = m_edit->Index;
        const auto& field = m_rows[index.Row].Fields[index.Column];
        std::visit([this, first, last]<class T>(const NumberBinding<T>&)
        {
            T value = 0;
            const auto parsed = std::from_chars(first, last, value);
            if (parsed.ec != std::errc() || parsed.ptr != last)
            {
                return;
            }
            if constexpr (std::is_floating_point_v<T>)
            {
                if (!std::isfinite(value))
                {
                    return;
                }
            }
            WriteNumber(value);
        }, field.Binding);

        m_edit->HasTyped = true;
        m_dirty = true;
    }

    void PropertiesEditor::WriteNumber(const Number& number)
    {
        const auto index = m_edit->Index;
        std::visit([&number]<class T>(const NumberBinding<T>& binding)
        {
            binding.Write(std::get<T>(number));
        }, m_rows[index.Row].Fields[index.Column].Binding);
        m_edit->HasAppliedValue = true;
        m_dirty = true;
    }
}
