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
        void RecordTransform(const WeakPtr<Actor>& target, const Transformf& before, const Transformf& after);
        bool CanUndo() const noexcept;
        bool CanRedo() const noexcept;
        void Undo();
        void Redo();
        void Clear() noexcept;

    private:
        struct EditTransaction
        {
            std::function<bool()> IsValid;
            std::function<void(bool redo)> Apply;
        };

        std::vector<EditTransaction> m_entries;
        std::size_t m_cursor = 0;
    };
}
