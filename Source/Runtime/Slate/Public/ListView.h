#pragma once

#include "NativeGameApi.h"
#include "LeafWidget.h"
#include "TextBlock.h"
#include <optional>
#include "ListView.generated.h"

namespace libe
{
    // Fixed-height, single-select rows with independent scrolling and recycled visible labels.
    LIBE_BEGIN_HOST_API
    LIBECLASS()
    class SLATE_API ListView final : public LeafWidget
    {
        GENERATED_BODY()

    public:
        struct Row
        {
            String Text;
            float TextInset = 6;
        };

        explicit ListView(std::shared_ptr<FontFace> font,
            std::span<const std::shared_ptr<FontFace>> fallbackFonts = {});
        void SetRows(std::vector<Row> rows);
        void SetSelectedRow(std::optional<std::size_t> row) noexcept;
        void ScrollToStart() noexcept;
        void RevealRow(std::size_t row) noexcept;
        bool Scroll(float vertical) noexcept;

        std::optional<std::size_t> HitTest(float x, float y) const noexcept;
        std::optional<std::size_t> GetSelectedRow() const noexcept;
        std::size_t GetFirstVisibleRow() const noexcept;
        std::size_t GetVisibleRowCount() const noexcept;
        std::size_t GetRowCount() const noexcept;
        SlateRect GetRowBounds(std::size_t row) const noexcept;
        float GetTextInset(std::size_t row) const noexcept;
        const TextBlock& GetLabel(std::size_t row) const;
        virtual void Paint(SlatePaintContext& context) const override;

    protected:
        virtual void ArrangeChildren(const SlateRect& bounds) noexcept override;

    private:
        std::size_t GetCapacity() const noexcept;
        std::size_t GetLastScrollPosition() const noexcept;
        static constexpr float kRowHeight = 22;
        std::shared_ptr<FontFace> m_font;
        std::vector<std::shared_ptr<FontFace>> m_fallbackFonts;
        std::vector<Row> m_rows;
        mutable std::vector<SharedPtr<TextBlock>> m_labels;
        std::optional<std::size_t> m_selected;
        std::size_t m_first = 0;
    };
    LIBE_END_HOST_API
}
