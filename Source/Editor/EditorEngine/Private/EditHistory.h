#pragma once

#include <functional>
#include <vector>

namespace libe
{
    class EditHistory final
    {
    public:
        EditHistory() = default;
        EditHistory(const EditHistory&) = delete;
        EditHistory& operator=(const EditHistory&) = delete;

        enum class Scope
        {
            Scene,
            Asset,
        };

        struct Change
        {
            // Validity is side-effect free. All targets must be available before replay.
            std::function<bool()> IsValid;
            // True applies the change. False reverses it. A failed step owns its own cleanup.
            std::function<void(bool redo)> Apply;
        };

        // Record an edit that was already applied, such as a live drag.
        void Record(Scope scope, std::function<bool()> isValid, std::function<void(bool redo)> apply);
        // Apply all changes as one history entry. An empty or unavailable transaction returns false.
        bool Execute(Scope scope, std::vector<Change> changes);
        bool CanUndo() const noexcept;
        bool CanRedo() const noexcept;
        void Undo();
        void Redo();
        void Discard(Scope scope);

    private:
        struct EditTransaction
        {
            Scope Owner;
            std::vector<Change> Changes;

            bool IsValid() const noexcept;
        };

        void Store(EditTransaction entry);
        void Apply(const EditTransaction& entry, bool redo);
        void EnsureIdle() const;

        std::vector<EditTransaction> m_entries;
        std::size_t m_cursor = 0;
        bool m_isApplying = false;
    };
}
