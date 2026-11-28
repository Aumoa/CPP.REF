#include "PropertiesEditor.h"
#include "EditorWorkspace.h"
#include "KeyboardState.h"
#include <charconv>
#include <cmath>
#include <string>

namespace libe
{
    void PropertiesEditor::AddHeading(String label)
    {
        m_rows.push_back(Row
        {
            .Label = std::move(label),
            .Read = {},
            .Write = {},
            .CaptureRestore = {},
        });
        m_dirty = true;
    }

    void PropertiesEditor::AddNumber(String label, std::function<float()> read, std::function<void(float)> write,
        std::function<Restore()> captureRestore)
    {
        m_rows.push_back(Row
        {
            .Label = std::move(label),
            .Read = std::move(read),
            .Write = std::move(write),
            .CaptureRestore = std::move(captureRestore),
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
        m_observers.clear();
        m_dirty = true;
    }

    void PropertiesEditor::BeginEdit(std::size_t row)
    {
        if (row >= m_rows.size() || !m_rows[row].Write)
        {
            return;
        }

        const auto& field = m_rows[row];
        m_edit = Edit
        {
            .RowIndex = row,
            .Original = field.Read(),
            .RestoreValue = field.CaptureRestore ? field.CaptureRestore() : Restore(),
        };
        m_dirty = true;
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
                m_rows[m_edit->RowIndex].Write(m_edit->Original);
            }
        }

        m_edit.reset();
        m_dirty = true;
    }

    void PropertiesEditor::HandleKey(Key key)
    {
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
        if (m_edit->Length == m_edit->Buffer.size() ||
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

    std::optional<std::size_t> PropertiesEditor::GetEditedRow() const noexcept
    {
        return m_edit ? std::optional(m_edit->RowIndex) : std::nullopt;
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

        for (std::size_t index = 0; index < m_rows.size(); ++index)
        {
            const auto& field = m_rows[index];
            if (!field.Read)
            {
                region.SetRow(index, field.Label);
            }
            else if (m_edit && m_edit->RowIndex == index && m_edit->HasTyped)
            {
                const std::u16string input(m_edit->Buffer.begin(), m_edit->Buffer.begin() + m_edit->Length);
                region.SetRow(index, String::Format(u"{}: {}", field.Label, input));
            }
            else
            {
                region.SetRow(index, String::Format(u"{}: {:.6g}", field.Label, field.Read()));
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

        float value = 0;
        const auto parsed = std::from_chars(first, last, value);
        if (parsed.ec == std::errc() && parsed.ptr == last && std::isfinite(value))
        {
            m_rows[m_edit->RowIndex].Write(value);
            m_edit->HasAppliedValue = true;
        }

        m_edit->HasTyped = true;
        m_dirty = true;
    }
}
