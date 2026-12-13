#include "Widget.h"
#include "PropertiesEditor.h"
#include "EditorWorkspace.h"
#include "KeyboardState.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <span>
#include <string>
#include <type_traits>
#include <utility>

namespace libe
{
    namespace
    {
        constexpr float kInset = 8;
        constexpr float kGap = 4;
        constexpr float kFieldHeight = 22;
        constexpr float kHeaderHeight = 30;
        constexpr float kSectionHeight = 24;
        constexpr float kSectionSpacing = 4;
        constexpr float kCheckboxSize = 16;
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

        const String& GetFieldLabel(const auto& field) noexcept
        {
            static const String kEmpty;
            if (const auto* number = std::get_if<PropertiesEditor::NumberField>(&field))
            {
                return number->Label;
            }
            return kEmpty;
        }
    }

    void PropertiesEditor::AddHeading(String label)
    {
        AddFields(RowKind::Fields, std::move(label), {});
    }

    void PropertiesEditor::AddSection(String title)
    {
        AddFields(RowKind::Section, std::move(title), {});
    }

    std::size_t PropertiesEditor::AddComponentSection(String title)
    {
        const auto row = m_rows.size();
        AddFields(RowKind::ComponentSection, std::move(title), {});
        return row;
    }

    void PropertiesEditor::AddButton(String label, std::function<void()> action)
    {
        if (action)
        {
            m_actions.emplace(m_rows.size(), std::move(action));
        }
        AddFields(RowKind::Button, std::move(label), {});
    }

    void PropertiesEditor::AddMenu(String label, std::function<std::vector<Choice>()> choices)
    {
        m_choices.emplace(m_rows.size(), std::move(choices));
        AddFields(RowKind::Button, std::move(label), {});
    }

    bool PropertiesEditor::InvokeAction(std::size_t row)
    {
        const auto found = m_actions.find(row);
        if (found == m_actions.end())
        {
            return false;
        }
        // An action may request a new schema, so do not execute a callback stored inside it.
        const auto action = found->second;
        action();
        return true;
    }

    std::vector<PropertiesEditor::Choice> PropertiesEditor::GetChoices(std::size_t row) const
    {
        const auto found = m_choices.find(row);
        if (found == m_choices.end())
        {
            return {};
        }
        auto choices = found->second();
        if (const auto& capture = m_rows[row].Capture)
        {
            for (auto& choice : choices)
            {
                choice.Select = [capture, select = std::move(choice.Select)]
                {
                    const auto edit = capture();
                    if (!edit.CanEdit)
                    {
                        return;
                    }
                    try
                    {
                        select();
                        if (edit.Commit)
                        {
                            edit.Commit();
                        }
                    }
                    catch (...)
                    {
                        if (edit.Cancel)
                        {
                            edit.Cancel();
                        }
                        throw;
                    }
                };
            }
        }
        return choices;
    }

    void PropertiesEditor::AddRow(String label, std::vector<NumberField> fields)
    {
        std::vector<Field> values;
        values.reserve(fields.size());
        for (auto& field : fields)
        {
            values.emplace_back(std::move(field));
        }
        AddFields(RowKind::Fields, std::move(label), std::move(values));
    }

    void PropertiesEditor::AddCheckboxAndText(ValueBinding<bool> checkbox, ValueBinding<String> text)
    {
        std::vector<Field> fields;
        fields.reserve(2);
        fields.emplace_back(std::move(checkbox));
        fields.emplace_back(std::move(text));
        AddFields(RowKind::Inline, String(), std::move(fields));
    }

    void PropertiesEditor::AddCheckbox(String label, ValueBinding<bool> checkbox)
    {
        AddFields(RowKind::Fields, std::move(label),
        {
            std::move(checkbox),
        });
    }

    void PropertiesEditor::AddText(String label, ValueBinding<String> text)
    {
        AddFields(RowKind::Fields, std::move(label),
        {
            std::move(text),
        });
    }

    void PropertiesEditor::AddFields(RowKind kind, String label, std::vector<Field> fields)
    {
        const bool section = kind == RowKind::Section || kind == RowKind::ComponentSection;
        const auto top = m_contentHeight + (section || kind == RowKind::Button ? kSectionSpacing : 0.0f);
        const auto height = kind == RowKind::Inline ? kHeaderHeight :
            (section ? kSectionHeight : kFieldHeight);
        const auto stackedOffset = m_stackedOffset;
        if (kind == RowKind::Fields && !fields.empty())
        {
            m_maxFieldCount = std::max(m_maxFieldCount, fields.size());
            m_stackedOffset += kFieldHeight;
        }

        m_rows.push_back(Row
        {
            .Kind = kind,
            .Label = std::move(label),
            .Fields = std::move(fields),
            .Top = top,
            .StackedOffset = stackedOffset,
        });
        m_contentHeight = top + height + kGap;
        m_dirty = true;
    }

    void PropertiesEditor::Observe(std::function<bool()> updateSnapshot)
    {
        m_observers.push_back(std::move(updateSnapshot));
    }

    void PropertiesEditor::Clear() noexcept
    {
        m_edit.reset();
        m_textEdit.reset();
        m_composition.clear();
        m_rows.clear();
        m_actions.clear();
        m_choices.clear();
        m_maxFieldCount = 0;
        m_contentHeight = 0.0f;
        m_stackedOffset = 0.0f;
        m_scrollOffset = 0.0f;
        m_observers.clear();
        m_dirty = true;
    }

    bool PropertiesEditor::Scroll(const SlateRect& bounds, float steps) noexcept
    {
        const auto offset = std::clamp(m_scrollOffset + steps * 3 * kFieldHeight, 0.0f, GetMaxScroll(bounds));
        return std::exchange(m_scrollOffset, offset) != offset;
    }

    bool PropertiesEditor::IsFieldDraggable(FieldIndex index) const
    {
        const auto* field = std::get_if<NumberField>(&m_rows[index.Row].Fields[index.Column]);
        return field && std::visit([](const auto& binding)
        {
            return static_cast<bool>(binding.Write);
        }, field->Binding);
    }

    void PropertiesEditor::TrackNumberEdits(std::size_t firstRow, const std::function<Restore()>& captureCommit)
    {
        for (auto& row : std::span(m_rows).subspan(firstRow))
        {
            for (auto& field : row.Fields)
            {
                if (auto* number = std::get_if<NumberField>(&field))
                {
                    number->CaptureCommit = captureCommit;
                }
            }
        }
    }

    void PropertiesEditor::TrackEdits(std::size_t firstRow, const CaptureEdit& capture)
    {
        for (auto& row : std::span(m_rows).subspan(firstRow))
        {
            row.Capture = capture;
        }
    }

    void PropertiesEditor::BeginEdit(FieldIndex index, std::optional<int32_t> dragX)
    {
        const auto& row = m_rows[index.Row];
        const auto& value = row.Fields[index.Column];
        if (!dragX)
        {
            if (const auto* toggle = std::get_if<ValueBinding<bool>>(&value); toggle && toggle->Write)
            {
                const auto edit = row.Capture ? row.Capture() : EditCallbacks();
                if (!edit.CanEdit)
                {
                    return;
                }
                toggle->Write(!toggle->Read());
                if (edit.Commit)
                {
                    edit.Commit();
                }
                m_dirty = true;
                return;
            }
            if (const auto* text = std::get_if<ValueBinding<String>>(&value); text && text->Write)
            {
                m_textEdit = TextEdit
                {
                    .Index = index,
                    .Buffer = std::u16string(text->Read().View()),
                };
                m_textEdit->Caret = m_textEdit->Buffer.size();
                m_dirty = true;
                return;
            }
        }
        if (!IsFieldDraggable(index))
        {
            return;
        }

        const auto& field = GetNumberField(index);
        auto edit = row.Capture ? row.Capture() : EditCallbacks
        {
            .Commit = field.CaptureCommit ? field.CaptureCommit() : Restore(),
            .Cancel = field.CaptureRestore ? field.CaptureRestore() : Restore(),
        };
        if (!edit.CanEdit)
        {
            return;
        }
        m_edit = Edit
        {
            .Index = index,
            .Original = std::visit([](const auto& binding) -> Number
            {
                return binding.Read();
            }, field.Binding),
            .RestoreValue = std::move(edit.Cancel),
            .CommitChange = std::move(edit.Commit),
            .DragX = dragX,
            .LastX = dragX.value_or(0),
        };
        if (!dragX)
        {
            const auto text = std::visit([](auto value)
            {
                if constexpr (std::is_floating_point_v<decltype(value)>)
                {
                    return String::Format(u"{:.6g}", value);
                }
                else
                {
                    return String::Format(u"{}", +value);
                }
            }, m_edit->Original);
            m_textEdit = TextEdit
            {
                .Index = index,
                .Buffer = std::u16string(text.View()),
                .Caret = text.Length(),
            };
        }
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
        const auto step = GetNumberField(index).DragStep;
        const auto value = std::visit([pixels, step](auto original) -> Number
        {
            return OffsetNumber(original, pixels, step);
        }, m_edit->Original);
        WriteNumber(value);
    }

    void PropertiesEditor::FinishEdit(bool cancel)
    {
        if (m_textEdit && !m_edit)
        {
            if (!cancel)
            {
                const auto index = m_textEdit->Index;
                const auto& row = m_rows[index.Row];
                const auto& binding = std::get<ValueBinding<String>>(row.Fields[index.Column]);
                const String value(m_textEdit->Buffer);
                if (value != binding.Read())
                {
                    const auto edit = row.Capture ? row.Capture() : EditCallbacks();
                    if (edit.CanEdit)
                    {
                        binding.Write(value);
                        if (edit.Commit)
                        {
                            edit.Commit();
                        }
                    }
                }
            }
            m_textEdit.reset();
            m_composition.clear();
            m_dirty = true;
            return;
        }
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

        if (!cancel && m_edit->HasAppliedValue && m_edit->CommitChange)
        {
            m_edit->CommitChange();
        }

        m_edit.reset();
        m_textEdit.reset();
        m_composition.clear();
        m_dirty = true;
    }

    bool PropertiesEditor::BeginNameEdit()
    {
        // Actor settings register a single inline text field.
        for (std::size_t row = 0; row < m_rows.size(); ++row)
        {
            const auto& fields = m_rows[row].Fields;
            for (std::size_t column = 0; column < fields.size(); ++column)
            {
                if (const auto* text = std::get_if<ValueBinding<String>>(&fields[column]); text && text->Write)
                {
                    BeginEdit(FieldIndex{row, column});
                    m_textEdit->SelectAll = true;
                    return true;
                }
            }
        }
        return false;
    }

    std::optional<PropertiesEditor::FieldIndex> PropertiesEditor::GetTextField() const noexcept
    {
        return m_textEdit ? std::optional(m_textEdit->Index) : std::nullopt;
    }

    void PropertiesEditor::SetComposition(std::u16string_view text)
    {
        if (m_textEdit && !m_edit && m_composition != text)
        {
            m_composition = text;
            m_dirty = true;
        }
    }

    std::u16string_view PropertiesEditor::GetTextEditBuffer() const noexcept
    {
        return m_textEdit->Buffer;
    }

    void PropertiesEditor::PlaceTextCaret(std::size_t offset) noexcept
    {
        // Keep the insertion point stable while the platform owns the composition.
        if (m_composition.empty())
        {
            m_textEdit->Caret = offset;
            m_textEdit->SelectAll = false;
            m_dirty = true;
        }
    }

    PropertiesEditor::TextEditDecoration PropertiesEditor::GetTextEditDecoration() const noexcept
    {
        return TextEditDecoration
        {
            .BeforeCaret = std::u16string_view(m_textEdit->Buffer).substr(0, m_textEdit->SelectAll ? 0 : m_textEdit->Caret),
            .Composition = m_composition,
            .IsSelected = m_textEdit->SelectAll && m_composition.empty(),
        };
    }

    void PropertiesEditor::MoveEdit(bool backwards)
    {
        const auto current = *GetEditedField();
        FinishEdit(false);
        std::optional<FieldIndex> first;
        std::optional<FieldIndex> previous;
        bool passedCurrent = false;
        for (std::size_t row = 0; row < m_rows.size(); ++row)
        {
            for (std::size_t column = 0; column < m_rows[row].Fields.size(); ++column)
            {
                const FieldIndex index{row, column};
                if (!IsFieldDraggable(index))
                {
                    continue;
                }

                if (backwards && index == current && previous)
                {
                    BeginEdit(*previous);
                    return;
                }
                if (!backwards && passedCurrent)
                {
                    BeginEdit(index);
                    return;
                }
                if (!first)
                {
                    first = index;
                }
                previous = index;
                passedCurrent = index == current;
            }
        }

        if (const auto wrap = backwards ? previous : first)
        {
            BeginEdit(*wrap);
        }
    }

    void PropertiesEditor::HandleKey(Key key, bool shift, bool shortcut)
    {
        if (IsDragging() && key != Key::Escape)
        {
            return;
        }

        if (m_textEdit)
        {
            auto& edit = *m_textEdit;
            auto& buffer = edit.Buffer;
            auto& caret = edit.Caret;
            const auto previous = [&]()
            {
                const bool surrogate = caret >= 2 && buffer[caret - 1] >= 0xdc00 && buffer[caret - 1] <= 0xdfff;
                return caret == 0 ? 0 : caret - (surrogate ? 2 : 1);
            };
            const auto next = [&]()
            {
                const bool surrogate = caret + 1 < buffer.size() && buffer[caret] >= 0xd800 && buffer[caret] <= 0xdbff;
                return caret == buffer.size() ? caret : caret + (surrogate ? 2 : 1);
            };
            if (shortcut && key == Key::A)
            {
                edit.SelectAll = true;
                m_dirty = true;
                return;
            }
            if (key == Key::Home || key == Key::End || key == Key::Left || key == Key::Right)
            {
                if (key == Key::Home || (key == Key::Left && edit.SelectAll))
                {
                    caret = 0;
                }
                else if (key == Key::End || (key == Key::Right && edit.SelectAll))
                {
                    caret = buffer.size();
                }
                else
                {
                    caret = key == Key::Left ? previous() : next();
                }
            }
            else if (key == Key::Backspace || key == Key::Delete)
            {
                if (edit.SelectAll)
                {
                    buffer.clear();
                    caret = 0;
                }
                else if (key == Key::Backspace)
                {
                    const auto start = previous();
                    buffer.erase(start, caret - start);
                    caret = start;
                }
                else
                {
                    buffer.erase(caret, next() - caret);
                }
            }
            else
            {
                switch (key)
                {
                case Key::Enter:
                    FinishEdit(false);
                    break;
                case Key::Tab:
                    if (m_edit)
                    {
                        MoveEdit(shift);
                    }
                    else
                    {
                        FinishEdit(false);
                    }
                    break;
                case Key::Escape:
                    FinishEdit(true);
                    break;
                default:
                    break;
                }
                return;
            }
            edit.SelectAll = false;
            if (m_edit && (key == Key::Backspace || key == Key::Delete))
            {
                ApplyNumber();
            }
            m_dirty = true;
            return;
        }

        if (key == Key::Escape)
        {
            FinishEdit(true);
        }
    }

    void PropertiesEditor::HandleText(char32_t codePoint)
    {
        if (m_textEdit)
        {
            if (m_edit && !((codePoint >= U'0' && codePoint <= U'9') || codePoint == U'.' ||
                codePoint == U'-' || codePoint == U'+' || codePoint == U'e' || codePoint == U'E'))
            {
                return;
            }
            if (codePoint < 0x20 || (codePoint >= 0x7f && codePoint <= 0x9f) ||
                (codePoint >= 0xd800 && codePoint <= 0xdfff) || codePoint > 0x10ffff)
            {
                return;
            }

            auto& edit = *m_textEdit;
            auto& buffer = edit.Buffer;
            if (edit.SelectAll)
            {
                edit.SelectAll = false;
                edit.Caret = 0;
                buffer.clear();
            }
            if (codePoint <= 0xffff)
            {
                buffer.insert(edit.Caret++, 1, static_cast<char16_t>(codePoint));
            }
            else
            {
                codePoint -= 0x10000;
                const char16_t pair[] =
                {
                    static_cast<char16_t>(0xd800 + (codePoint >> 10)),
                    static_cast<char16_t>(0xdc00 + (codePoint & 0x3ff)),
                };
                buffer.insert(edit.Caret, pair, 2);
                edit.Caret += 2;
            }
            if (m_edit)
            {
                ApplyNumber();
            }
            m_dirty = true;
        }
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
        const bool stacked = IsStacked(width);
        const auto& item = m_rows[row];
        const auto top = std::round(bounds.Y) + kInset + item.Top + (stacked ? item.StackedOffset : 0) -
            std::min(m_scrollOffset, GetMaxScroll(bounds));
        if (item.Kind == RowKind::Inline)
        {
            return RowLayout
            {
                .Kind = item.Kind,
                .Label = {left, top, width, kHeaderHeight},
                .Content = {left + kGap, top + (kHeaderHeight - kFieldHeight) / 2,
                    std::max(0.0f, width - 2 * kGap), kFieldHeight},
            };
        }
        if (GetFieldCount(row) == 0)
        {
            const bool section = item.Kind == RowKind::Section || item.Kind == RowKind::ComponentSection;
            const auto height = section ? kSectionHeight : kFieldHeight;
            const auto menuWidth = item.Kind == RowKind::ComponentSection ? std::min(width, height) : 0.0f;
            return RowLayout
            {
                .Kind = item.Kind,
                .Label = {left, top, width - menuWidth, height},
                .Content = {left + width - menuWidth, top, menuWidth, height},
            };
        }
        if (stacked)
        {
            return RowLayout
            {
                .Kind = item.Kind,
                .Label = {left, top, width, kFieldHeight},
                .Content = {left, top + kFieldHeight, width, kFieldHeight},
            };
        }

        const auto labelWidth = std::floor(std::min(width - minContent - kGap,
            std::clamp(width * 0.34f, kMinLabelWidth, kMaxLabelWidth)));
        return RowLayout
        {
            .Kind = item.Kind,
            .Label = {left, top, labelWidth, kFieldHeight},
            .Content = {left + labelWidth + kGap, top, width - labelWidth - kGap, kFieldHeight},
        };
    }

    bool PropertiesEditor::IsStacked(float width) const noexcept
    {
        return m_maxFieldCount != 0 &&
            width < kMinLabelWidth + static_cast<float>(m_maxFieldCount) * (kMinFieldWidth + kGap);
    }

    float PropertiesEditor::GetMaxScroll(const SlateRect& bounds) const noexcept
    {
        const auto width = std::round(bounds.X + bounds.Width) - std::round(bounds.X) - 2 * kInset;
        const auto height = m_contentHeight + (IsStacked(width) ? m_stackedOffset : 0);
        return std::max(0.0f, height + 2 * kInset - bounds.Height);
    }

    PropertiesEditor::FieldLayout PropertiesEditor::GetFieldLayout(const RowLayout& row, FieldIndex index) const noexcept
    {
        const auto& fields = m_rows[index.Row].Fields;
        if (row.Kind == RowKind::Inline)
        {
            const auto& content = row.Content;
            const auto checkboxWidth = std::min(content.Width, kCheckboxSize);
            const auto textOffset = std::min(content.Width, checkboxWidth + 2 * kGap);
            if (index.Column == 0)
            {
                return FieldLayout
                {
                    .Label = {},
                    .Value = {content.X, content.Y + (content.Height - kCheckboxSize) / 2,
                        checkboxWidth, kCheckboxSize},
                };
            }
            return FieldLayout
            {
                .Label = {},
                .Value = {content.X + textOffset, content.Y, content.Width - textOffset, content.Height},
            };
        }
        auto value = row.GetField(index.Column, fields.size());
        if (std::holds_alternative<ValueBinding<bool>>(fields[index.Column]))
        {
            value.Y += (value.Height - kCheckboxSize) / 2;
            value.Width = std::min(value.Width, kCheckboxSize);
            value.Height = kCheckboxSize;
        }
        SlateRect label;
        const auto& fieldLabel = GetFieldLabel(fields[index.Column]);
        if (fieldLabel)
        {
            const auto desired = static_cast<float>(fieldLabel.Length()) * 8 + 3;
            const auto width = std::floor(std::min(desired, value.Width * 0.4f));
            label = SlateRect
            {
                value.X, value.Y, width, value.Height,
            };
            value.X += width;
            value.Width -= width;
        }
        else if (fields.size() == 1 && std::holds_alternative<NumberField>(fields[index.Column]))
        {
            label = row.Label;
        }
        return FieldLayout{label, value};
    }

    std::optional<bool> PropertiesEditor::GetCheckboxValue(FieldIndex index) const
    {
        if (const auto* checkbox = std::get_if<ValueBinding<bool>>(&m_rows[index.Row].Fields[index.Column]))
        {
            return checkbox->Read();
        }
        return std::nullopt;
    }

    std::optional<PropertiesEditor::FieldHit> PropertiesEditor::GetFieldAt(const Widget& widget, float x, float y) const noexcept
    {
        if (!widget.ContainsPoint(x, y))
        {
            return std::nullopt;
        }
        const auto point = widget.RootToLayout(SlatePoint
        {
            x, y,
        });
        return GetFieldAt(widget.GetBounds(), point.X, point.Y);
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
            if (layout.Label.Y < bounds.Y)
            {
                continue;
            }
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

    std::optional<std::size_t> PropertiesEditor::GetActionAt(const Widget& widget, float x, float y) const noexcept
    {
        if (!widget.ContainsPoint(x, y))
        {
            return std::nullopt;
        }
        const auto point = widget.RootToLayout(SlatePoint
        {
            x, y,
        });
        return GetActionAt(widget.GetBounds(), point.X, point.Y);
    }

    std::optional<std::size_t> PropertiesEditor::GetActionAt(const SlateRect& bounds, float x, float y) const noexcept
    {
        if (bounds.Contains(x, y))
        {
            for (std::size_t row = 0; row < m_rows.size(); ++row)
            {
                const auto kind = m_rows[row].Kind;
                if (kind != RowKind::Button && kind != RowKind::ComponentSection)
                {
                    continue;
                }
                const auto layout = GetRowLayout(bounds, row);
                const auto& button = kind == RowKind::Button ? layout.Label : layout.Content;
                if (button.Y >= bounds.Y && button.Contains(x, y))
                {
                    return row;
                }
            }
        }
        return std::nullopt;
    }

    std::optional<PropertiesEditor::FieldIndex> PropertiesEditor::GetEditedField() const noexcept
    {
        if (m_textEdit)
        {
            return m_textEdit->Index;
        }
        return m_edit ? std::optional(m_edit->Index) : std::nullopt;
    }

    bool PropertiesEditor::Refresh(PropertiesWindow& region)
    {
        const auto& bounds = region.GetBounds();
        bool changed = m_dirty;
        if (const auto edited = GetEditedField())
        {
            const auto layout = GetRowLayout(bounds, edited->Row);
            const auto field = GetFieldLayout(layout, *edited);
            const auto offset = std::min(m_scrollOffset, GetMaxScroll(bounds));
            const auto bottom = field.Value.Y + field.Value.Height;
            const auto adjustment = layout.Label.Y < bounds.Y ?
                layout.Label.Y - bounds.Y : std::max(0.0f, bottom - bounds.Y - bounds.Height);
            m_scrollOffset = std::clamp(offset + adjustment, 0.0f, GetMaxScroll(bounds));
            changed |= m_scrollOffset != offset;
        }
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
                region.SetRow(textIndex++, GetFieldLabel(field));
                if (m_edit && m_textEdit && m_edit->Index == FieldIndex{row, column})
                {
                    region.SetRow(textIndex++, String(m_textEdit->Buffer));
                }
                else if (const auto* textBinding = std::get_if<ValueBinding<String>>(&field))
                {
                    if (m_textEdit && m_textEdit->Index == FieldIndex{row, column})
                    {
                        if (m_composition.empty())
                        {
                            region.SetRow(textIndex++, String(m_textEdit->Buffer));
                        }
                        else
                        {
                            auto preview = m_textEdit->SelectAll ? std::u16string() : m_textEdit->Buffer;
                            preview.insert(m_textEdit->SelectAll ? 0 : m_textEdit->Caret, m_composition);
                            region.SetRow(textIndex++, String(preview));
                        }
                    }
                    else
                    {
                        region.SetRow(textIndex++, textBinding->Read());
                    }
                }
                else if (std::holds_alternative<ValueBinding<bool>>(field))
                {
                    region.SetRow(textIndex++, String());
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
                    }, std::get<NumberField>(field).Binding);
                    region.SetRow(textIndex++, text);
                }
            }
        }

        m_dirty = false;
        return true;
    }

    const PropertiesEditor::NumberField& PropertiesEditor::GetNumberField(FieldIndex index) const
    {
        return std::get<NumberField>(m_rows[index.Row].Fields[index.Column]);
    }

    void PropertiesEditor::ApplyNumber()
    {
        // Numeric formatting and HandleTextInput restrict this buffer to ASCII.
        std::string buffer(m_textEdit->Buffer.size(), '\0');
        std::ranges::transform(m_textEdit->Buffer, buffer.begin(), [](char16_t codeUnit)
        {
            return static_cast<char>(codeUnit);
        });
        const auto* first = buffer.data();
        const auto* last = first + buffer.size();
        if (first != last && *first == '+' && first + 1 != last && first[1] != '-')
        {
            ++first;
        }

        const auto index = m_edit->Index;
        const auto& field = GetNumberField(index);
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

        m_dirty = true;
    }

    void PropertiesEditor::WriteNumber(const Number& number)
    {
        const auto index = m_edit->Index;
        std::visit([&number]<class T>(const NumberBinding<T>& binding)
        {
            binding.Write(std::get<T>(number));
        }, GetNumberField(index).Binding);
        m_edit->HasAppliedValue = true;
        m_dirty = true;
    }
}
