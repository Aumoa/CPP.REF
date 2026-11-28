#pragma once

#include "String_.h"
#include <array>
#include <functional>
#include <optional>
#include <vector>

namespace libe
{
    class EditorRegion;
    enum class Key;

    // Native editor schema. The owner binds callbacks and clears them when the target changes.
    class PropertiesEditor
    {
    public:
        using Restore = std::function<void()>;

        void AddHeading(String label);
        void AddNumber(String label, std::function<float()> read, std::function<void(float)> write,
            std::function<Restore()> captureRestore = {});
        void Observe(std::function<bool()> updateSnapshot);
        void Clear() noexcept;
        void BeginEdit(std::size_t row);
        void FinishEdit(bool cancel);
        void HandleKey(Key key);
        void HandleText(char32_t codePoint);
        std::size_t GetRowCount() const noexcept;
        std::optional<std::size_t> GetEditedRow() const noexcept;
        bool Refresh(EditorRegion& region);

    private:
        struct Row
        {
            String Label;
            std::function<float()> Read;
            std::function<void(float)> Write;
            std::function<Restore()> CaptureRestore;
        };

        struct Edit
        {
            std::size_t RowIndex;
            float Original;
            Restore RestoreValue;
            std::array<char, 32> Buffer = {};
            std::size_t Length = 0;
            bool HasTyped = false;
            bool HasAppliedValue = false;
        };

        void ApplyNumber();

        std::vector<Row> m_rows;
        std::vector<std::function<bool()>> m_observers;
        std::optional<Edit> m_edit;
        bool m_dirty = true;
    };
}
