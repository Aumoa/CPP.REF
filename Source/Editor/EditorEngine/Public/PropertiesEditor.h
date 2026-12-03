#pragma once

#include "String_.h"
#include "SlateLayout.h"
#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <map>
#include <string>
#include <variant>
#include <vector>

namespace libe
{
    class Widget;
    class PropertiesWindow;
    enum class Key;

    // Native editor schema. The owner binds callbacks and clears them when the target changes.
    class PropertiesEditor
    {
    public:
        using Restore = std::function<void()>;

        struct EditCallbacks
        {
            Restore Commit;
            Restore Cancel;
            bool CanEdit = true;
        };

        using CaptureEdit = std::function<EditCallbacks()>;

        template<class T>
        struct ValueBinding
        {
            std::function<T()> Read;
            std::function<void(T)> Write;
        };

        template<class T>
        using NumberBinding = ValueBinding<T>;

        struct NumberField
        {
            String Label;
            std::variant<NumberBinding<float>, NumberBinding<double>,
                NumberBinding<int8_t>, NumberBinding<uint8_t>, NumberBinding<int16_t>, NumberBinding<uint16_t>,
                NumberBinding<int32_t>, NumberBinding<uint32_t>, NumberBinding<int64_t>, NumberBinding<uint64_t>> Binding;
            // Used by floating-point fields. Integer fields move one unit per pixel.
            double DragStep = 0.01;
            std::function<Restore()> CaptureRestore = {};
            std::function<Restore()> CaptureCommit = {};
        };

        struct FieldIndex
        {
            std::size_t Row;
            std::size_t Column;

            bool operator==(const FieldIndex&) const noexcept = default;
        };

        enum class RowKind
        {
            Fields,
            Inline,
            Section,
            ComponentSection,
            Button,
        };

        struct RowLayout
        {
            RowKind Kind;
            SlateRect Label;
            SlateRect Content;

            SlateRect GetField(std::size_t column, std::size_t count) const noexcept;
        };

        struct FieldLayout
        {
            SlateRect Label;
            SlateRect Value;
        };

        struct FieldHit
        {
            FieldIndex Index;
            bool IsLabel;
        };

        void AddHeading(String label);
        void AddSection(String title);
        std::size_t AddComponentSection(String title);
        struct Choice
        {
            String Label;
            std::function<void()> Select;
        };

        void AddButton(String label, std::function<void()> action = {});
        void AddMenu(String label, std::function<std::vector<Choice>()> choices);
        bool InvokeAction(std::size_t row);
        std::vector<Choice> GetChoices(std::size_t row) const;
        void AddRow(String label, std::vector<NumberField> fields);
        void TrackNumberEdits(std::size_t firstRow, const std::function<Restore()>& captureCommit);
        void TrackEdits(std::size_t firstRow, const CaptureEdit& capture);
        void AddCheckboxAndText(ValueBinding<bool> checkbox, ValueBinding<String> text);
        void AddCheckbox(String label, ValueBinding<bool> checkbox);
        void AddText(String label, ValueBinding<String> text);
        void Observe(std::function<bool()> updateSnapshot);
        void Clear() noexcept;
        bool Scroll(const SlateRect& bounds, float steps) noexcept;
        void BeginEdit(FieldIndex index, std::optional<int32_t> dragX = std::nullopt);
        bool IsFieldDraggable(FieldIndex index) const;
        bool IsDragging() const noexcept;
        void DragTo(int32_t x);
        void FinishEdit(bool cancel);
        void HandleKey(Key key, bool shift, bool shortcut);
        bool BeginNameEdit();
        void SetComposition(std::u16string_view text);
        std::u16string_view GetTextEditBuffer() const noexcept;
        void PlaceTextCaret(std::size_t offset) noexcept;

        struct TextEditDecoration
        {
            std::u16string_view BeforeCaret;
            std::u16string_view Composition;
            bool IsSelected;
        };
        TextEditDecoration GetTextEditDecoration() const noexcept;
        std::optional<FieldIndex> GetTextField() const noexcept;
        void HandleText(char32_t codePoint);
        std::size_t GetRowCount() const noexcept;
        std::size_t GetFieldCount(std::size_t row) const noexcept;
        RowLayout GetRowLayout(const SlateRect& bounds, std::size_t row) const noexcept;
        FieldLayout GetFieldLayout(const RowLayout& row, FieldIndex index) const noexcept;
        std::optional<bool> GetCheckboxValue(FieldIndex index) const;
        std::optional<FieldHit> GetFieldAt(const SlateRect& bounds, float x, float y) const noexcept;
        std::optional<FieldHit> GetFieldAt(const Widget& widget, float x, float y) const noexcept;
        std::optional<std::size_t> GetActionAt(const SlateRect& bounds, float x, float y) const noexcept;
        std::optional<std::size_t> GetActionAt(const Widget& widget, float x, float y) const noexcept;
        std::optional<FieldIndex> GetEditedField() const noexcept;
        bool Refresh(PropertiesWindow& region);

    private:
        using Number = std::variant<float, double, int8_t, uint8_t, int16_t, uint16_t,
            int32_t, uint32_t, int64_t, uint64_t>;
        using Field = std::variant<NumberField, ValueBinding<String>, ValueBinding<bool>>;

        struct Row
        {
            RowKind Kind;
            String Label;
            std::vector<Field> Fields;
            float Top;
            float StackedOffset;
            CaptureEdit Capture = {};
        };

        struct Edit
        {
            FieldIndex Index;
            Number Original;
            Restore RestoreValue;
            Restore CommitChange;
            std::optional<int32_t> DragX;
            int32_t LastX = 0;
            bool HasAppliedValue = false;
        };

        struct TextEdit
        {
            FieldIndex Index;
            std::u16string Buffer;
            std::size_t Caret = 0;
            bool SelectAll = false;
        };

        void MoveEdit(bool backwards);
        bool IsStacked(float width) const noexcept;
        float GetMaxScroll(const SlateRect& bounds) const noexcept;
        void AddFields(RowKind kind, String label, std::vector<Field> fields);
        const NumberField& GetNumberField(FieldIndex index) const;
        void ApplyNumber();
        void WriteNumber(const Number& number);

        std::vector<Row> m_rows;
        std::map<std::size_t, std::function<void()>> m_actions;
        std::map<std::size_t, std::function<std::vector<Choice>()>> m_choices;
        std::size_t m_maxFieldCount = 0;
        float m_contentHeight = 0.0f;
        float m_stackedOffset = 0.0f;
        float m_scrollOffset = 0.0f;
        std::vector<std::function<bool()>> m_observers;
        std::optional<Edit> m_edit;
        std::optional<TextEdit> m_textEdit;
        std::u16string m_composition;
        bool m_dirty = true;
    };
}
