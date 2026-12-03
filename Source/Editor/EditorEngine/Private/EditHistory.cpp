#include "EditHistory.h"
#include <algorithm>
#include <span>

namespace libe
{
    void EditHistory::Record(Scope scope, std::function<bool()> isValid, std::function<void(bool redo)> apply)
    {
        EditTransaction entry
        {
            .Owner = scope,
            .IsValid = std::move(isValid),
            .Apply = std::move(apply),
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

    void EditHistory::RecordTransform(const WeakPtr<Actor>& target, const Transformf& before, const Transformf& after)
    {
        const bool positionChanged = before.Position != after.Position;
        const bool rotationChanged = before.Rotation != after.Rotation;
        const bool scaleChanged = before.Scale != after.Scale;
        if (!positionChanged && !rotationChanged && !scaleChanged)
        {
            return;
        }

        const auto original = target.Lock();
        if (!original)
        {
            return;
        }
        const auto id = GetId(original.AsRef());
        Record(Scope::Scene, [this, id]
            {
                return static_cast<bool>(Resolve(id));
            },
            [this, id, before, after, positionChanged, rotationChanged, scaleChanged](bool redo)
            {
                if (const auto actor = static_pointer_cast<Actor>(Resolve(id)))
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
            });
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
            const auto& entry = m_entries[m_cursor - 1];
            if (entry.IsValid())
            {
                entry.Apply(false);
                --m_cursor;
                return;
            }
            --m_cursor;
        }
    }

    void EditHistory::Redo()
    {
        while (m_cursor != m_entries.size())
        {
            const auto& entry = m_entries[m_cursor];
            if (entry.IsValid())
            {
                entry.Apply(true);
                ++m_cursor;
                return;
            }
            ++m_cursor;
        }
    }

    void EditHistory::DiscardSceneEdits() noexcept
    {
        const auto isSceneEdit = [](const EditTransaction& entry)
        {
            return entry.Owner == Scope::Scene;
        };
        m_entries.erase(std::remove_if(m_entries.begin() + m_cursor, m_entries.end(), isSceneEdit), m_entries.end());
        const auto middle = m_entries.begin() + m_cursor;
        const auto end = std::remove_if(m_entries.begin(), middle, isSceneEdit);
        m_cursor = static_cast<std::size_t>(end - m_entries.begin());
        m_entries.erase(end, middle);
        m_targets.clear();
    }
}
