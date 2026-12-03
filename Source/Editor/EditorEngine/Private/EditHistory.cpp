#include "EditHistory.h"
#include <algorithm>
#include <exception>
#include <span>
#include <stdexcept>
#include <utility>

namespace libe
{
    bool EditHistory::EditTransaction::IsValid() const noexcept
    {
        return std::ranges::all_of(Changes, [](const Change& change)
        {
            return change.IsValid();
        });
    }

    void EditHistory::EnsureIdle() const
    {
        if (m_isApplying)
        {
            throw std::logic_error("An edit callback cannot modify its active history.");
        }
    }

    void EditHistory::Record(Scope scope, std::function<bool()> isValid, std::function<void(bool redo)> apply)
    {
        EnsureIdle();
        std::vector<Change> changes;
        changes.push_back(Change
        {
            .IsValid = std::move(isValid),
            .Apply = std::move(apply),
        });
        Store(EditTransaction
        {
            .Owner = scope,
            .Changes = std::move(changes),
        });
    }

    bool EditHistory::Execute(Scope scope, std::vector<Change> changes)
    {
        EnsureIdle();
        EditTransaction entry
        {
            .Owner = scope,
            .Changes = std::move(changes),
        };
        if (entry.Changes.empty() || !entry.IsValid())
        {
            return false;
        }

        // Reserve before changing the document. Store can then commit without allocating.
        if (m_cursor == m_entries.capacity())
        {
            m_entries.reserve(m_cursor + std::max(m_cursor, std::size_t(1)));
        }
        Apply(entry, true);
        Store(std::move(entry));
        return true;
    }

    void EditHistory::Store(EditTransaction entry)
    {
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

    void EditHistory::Apply(const EditTransaction& entry, bool redo)
    {
        struct ApplyScope
        {
            bool& IsApplying;

            ~ApplyScope()
            {
                IsApplying = false;
            }
        };

        m_isApplying = true;
        const ApplyScope scope
        {
            .IsApplying = m_isApplying,
        };
        const auto& changes = entry.Changes;
        const auto indexAt = [redo, size = changes.size()](std::size_t step)
        {
            return redo ? step : size - 1 - step;
        };
        std::size_t completed = 0;
        try
        {
            for (; completed < changes.size(); ++completed)
            {
                changes[indexAt(completed)].Apply(redo);
            }
        }
        catch (...)
        {
            bool rollbackFailed = false;
            while (completed != 0)
            {
                try
                {
                    changes[indexAt(--completed)].Apply(!redo);
                }
                catch (...)
                {
                    rollbackFailed = true;
                }
            }
            if (rollbackFailed)
            {
                m_entries.clear();
                m_cursor = 0;
                std::throw_with_nested(std::runtime_error("Edit rollback could not complete. The history was cleared."));
            }
            throw;
        }
    }

    bool EditHistory::CanUndo() const noexcept
    {
        return std::ranges::any_of(std::span(m_entries).first(m_cursor), &EditTransaction::IsValid);
    }

    bool EditHistory::CanRedo() const noexcept
    {
        return std::ranges::any_of(std::span(m_entries).subspan(m_cursor), &EditTransaction::IsValid);
    }

    void EditHistory::Undo()
    {
        EnsureIdle();
        for (auto cursor = m_cursor; cursor != 0; --cursor)
        {
            const auto& entry = m_entries[cursor - 1];
            if (entry.IsValid())
            {
                Apply(entry, false);
                m_cursor = cursor - 1;
                return;
            }
        }
        m_cursor = 0;
    }

    void EditHistory::Redo()
    {
        EnsureIdle();
        for (auto cursor = m_cursor; cursor != m_entries.size(); ++cursor)
        {
            const auto& entry = m_entries[cursor];
            if (entry.IsValid())
            {
                Apply(entry, true);
                m_cursor = cursor + 1;
                return;
            }
        }
        m_cursor = m_entries.size();
    }

    void EditHistory::Discard(Scope scope)
    {
        EnsureIdle();
        const auto matchesScope = [scope](const EditTransaction& entry)
        {
            return entry.Owner == scope;
        };
        m_entries.erase(std::remove_if(m_entries.begin() + m_cursor, m_entries.end(), matchesScope), m_entries.end());
        const auto middle = m_entries.begin() + m_cursor;
        const auto end = std::remove_if(m_entries.begin(), middle, matchesScope);
        m_cursor = static_cast<std::size_t>(end - m_entries.begin());
        m_entries.erase(end, middle);
    }
}
