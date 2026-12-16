#pragma once

#include "NativeGameApi.h"
#include "LeafWidget.h"
#include "TextBlock.h"
#include <cstdint>
#include <optional>
#include <unordered_set>
#include "TreeView.generated.h"

namespace libe
{
    // A scrollable tree with overridable row content and stable expansion across model updates.
    LIBE_BEGIN_HOST_API
    LIBECLASS()
    class SLATE_API TreeView : public LeafWidget
    {
        GENERATED_BODY()

    public:
        using ItemKey = std::uintptr_t;

        struct Item
        {
            ItemKey Key;
            uint32_t Depth;
            String Text;
            std::optional<std::array<float, 4>> Background;
        };

        enum class DropZone
        {
            Before,
            On,
            After,
        };

        struct DropTarget
        {
            std::optional<std::size_t> Item;
            DropZone Zone = DropZone::On;
            uint32_t Depth = 0;

            bool operator==(const DropTarget&) const = default;
        };

        explicit TreeView(std::shared_ptr<FontFace> font,
            std::span<const std::shared_ptr<FontFace>> fallbackFonts = {}, float topPadding = 0);

        // Supply unique keys in preorder. Roots have depth zero and children are one level deeper.
        // Item indices are valid until the next SetItems. New branches start expanded.
        void SetItems(std::vector<Item> items);
        void SetItemText(std::size_t item, String text);
        void SetSelectedItem(std::optional<std::size_t> item) noexcept;
        void SetMarkedItem(std::optional<std::size_t> item) noexcept;
        void SetDropIndicator(std::optional<DropTarget> target) noexcept;
        std::optional<std::size_t> GetSelectedItem() const noexcept;
        std::optional<std::size_t> GetParentItem(std::size_t item) const noexcept;
        std::optional<std::size_t> GetAdjacentItem(std::optional<std::size_t> item, bool forward) const noexcept;
        bool IsExpanded(std::size_t item) const noexcept;
        bool SetExpanded(std::size_t item, bool expanded);
        void RevealItem(std::size_t item);
        bool ScrollRows(int rows) noexcept;

        // Pointer positions use output pixels. Row bounds and indentation use local logical units.
        std::optional<std::size_t> HitTest(float x, float y) const noexcept;
        // Outside the rows' area returns nullopt. Empty space has a target with no item.
        // The host validates the target and applies the model change.
        std::optional<DropTarget> FindDropTarget(float x, float y) const noexcept;
        bool ToggleDisclosureAt(float x, float y);
        SlateRect GetVisibleItemRect(std::size_t item) const noexcept;
        uint32_t GetDepthAt(std::size_t item, float x) const noexcept;
        virtual bool OnPointerButton(int button, float x, float y, bool isDown) override;
        virtual bool OnPointerWheel(float x, float y, float horizontal, float vertical, bool isPrecise) override;
        virtual void Paint(SlatePaintContext& context) const override;

    protected:
        virtual void ArrangeChildren(const SlateRect& bounds) noexcept override;
        // Override to paint custom row content in the clipped area after the disclosure control.
        virtual void PaintItem(SlatePaintContext& context, const SlateGeometry& content,
            const Item& item, std::size_t visibleSlot) const;

    private:
        bool HasChildren(std::size_t item) const noexcept;
        std::size_t GetCapacity() const noexcept;
        std::size_t GetLastScrollPosition() const noexcept;
        uint32_t GetIndentDepth(std::size_t item) const noexcept;
        float GetDisclosureX(std::size_t item) const noexcept;
        void RebuildVisibleItems();

        static constexpr float kRowHeight = 22;
        static constexpr float kIndent = 12;
        static constexpr float kDisclosureWidth = 16;
        std::shared_ptr<FontFace> m_font;
        std::vector<std::shared_ptr<FontFace>> m_fallbackFonts;
        float m_topPadding;
        std::vector<Item> m_items;
        std::vector<std::optional<std::size_t>> m_parents;
        std::unordered_set<ItemKey> m_collapsed;
        std::vector<std::size_t> m_visible;
        mutable std::vector<SharedPtr<TextBlock>> m_labels;
        std::optional<std::size_t> m_selected;
        std::optional<DropTarget> m_dropIndicator;
        std::size_t m_first = 0;
    };
    LIBE_END_HOST_API
}
