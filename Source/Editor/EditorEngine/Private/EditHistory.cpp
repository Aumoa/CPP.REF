#include "EditHistory.h"
#include <algorithm>
#include <span>

namespace libe
{
    void EditHistory::RecordTransform(const WeakPtr<Actor>& target, const Transformf& before, const Transformf& after)
    {
        const bool positionChanged = before.Position != after.Position;
        const bool rotationChanged = before.Rotation != after.Rotation;
        const bool scaleChanged = before.Scale != after.Scale;
        if (!positionChanged && !rotationChanged && !scaleChanged)
        {
            return;
        }

        EditTransaction entry
        {
            .IsValid = [target]
            {
                return !target.IsExpired();
            },
            .Apply = [target, before, after, positionChanged, rotationChanged, scaleChanged](bool redo)
            {
                if (const auto actor = target.Lock())
                {
                    const auto& value = redo ? after : before;
                    auto transform = actor->GetTransform();
                    if (positionChanged)
                    {
                        transform.Position = value.Position;
                    }
                    if (rotationChanged)
                    {
                        transform.Rotation = value.Rotation;
                    }
                    if (scaleChanged)
                    {
                        transform.Scale = value.Scale;
                    }
                    actor->SetTransform(transform);
                }
            },
        };

        if (m_cursor == m_entries.size())
        {
            m_entries.push_back(std::move(entry));
            ++m_cursor;
        }
        else
        {
            m_entries[m_cursor++] = std::move(entry);
            m_entries.resize(m_cursor);
        }
    }

    bool EditHistory::CanUndo() const noexcept
    {
        return std::ranges::any_of(std::span(m_entries).first(m_cursor), [](const EditTransaction& entry)
        {
            return entry.IsValid();
        });
    }

    bool EditHistory::CanRedo() const noexcept
    {
        return std::ranges::any_of(std::span(m_entries).subspan(m_cursor), [](const EditTransaction& entry)
        {
            return entry.IsValid();
        });
    }

    void EditHistory::Undo()
    {
        while (m_cursor != 0)
        {
            const auto& entry = m_entries[--m_cursor];
            if (entry.IsValid())
            {
                entry.Apply(false);
                return;
            }
        }
    }

    void EditHistory::Redo()
    {
        while (m_cursor != m_entries.size())
        {
            const auto& entry = m_entries[m_cursor++];
            if (entry.IsValid())
            {
                entry.Apply(true);
                return;
            }
        }
    }

    void EditHistory::Clear() noexcept
    {
        m_entries.clear();
        m_cursor = 0;
    }
}
