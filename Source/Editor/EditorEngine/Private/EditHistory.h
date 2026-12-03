#pragma once

#include "Actor.h"
#include "WeakPtr.h"
#include <functional>
#include <vector>

namespace libe
{
    class EditHistory final
    {
    public:
        enum class Scope
        {
            Scene,
            Asset,
        };

        void Record(Scope scope, std::function<bool()> isValid, std::function<void(bool redo)> apply);
        void RecordTransform(const WeakPtr<Actor>& target, const Transformf& before, const Transformf& after);
        bool CanUndo() const noexcept;
        bool CanRedo() const noexcept;
        void Undo();
        void Redo();
        void DiscardSceneEdits() noexcept;

    private:
        struct EditTransaction
        {
            Scope Owner;
            std::function<bool()> IsValid;
            std::function<void(bool redo)> Apply;
        };

        std::vector<EditTransaction> m_entries;
        std::size_t m_cursor = 0;
    };
}
