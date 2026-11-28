#pragma once

#include "ActorInspector.h"
#include "Panel.h"
#include "TextBlock.h"
#include <optional>
#include "EditorWorkspace.generated.h"

namespace libe
{
    class Engine;
    class PropertiesEditor;

    // A docked pane with a shared content rectangle and up to two tabs.
    LIBECLASS()
    class EditorDockWindow final : public Panel
    {
        GENERATED_BODY()

    public:
        EditorDockWindow() noexcept;

        LIBEFUNCTION()
        void Configure(int tab);
        void Prepare(const std::shared_ptr<FontFace>& font);
        bool HitsTabBar(float x, float y) const noexcept;
        bool SelectTab(float x, float y) noexcept;
        bool IsSecondTabSelected() const noexcept;
        void Paint(std::vector<SlateColorRect>& draws) const;

    protected:
        virtual SlateSize MeasureContent() noexcept override;
        virtual void ArrangeChildren(const SlateRect& bounds) noexcept override;

    private:
        std::array<String, 2> m_titles;
        std::array<SharedPtr<TextBlock>, 2> m_labels;
        SlateRect m_tabBar;
        std::array<SlateRect, 2> m_tabButtons;
        std::size_t m_activeTab = 0;
    };

    LIBECLASS()
    class EditorRegion final : public Widget
    {
        GENERATED_BODY()

    public:
        enum class Kind
        {
            Outliner,
            Viewport,
            Properties,
        };

        LIBEFUNCTION()
        void Configure(int kind);
        Kind GetKind() const noexcept;
        void Prepare(const std::shared_ptr<FontFace>& font, std::span<const std::shared_ptr<FontFace>> fallbackFonts);
        void SetRow(std::size_t index, String text);
        void ClearRows() noexcept;
        bool ScrollRows(int rows) noexcept;
        bool RevealRow(std::size_t row) noexcept;
        std::size_t FindTextCaret(std::u16string_view text, float fieldX, float clickX, bool alreadyFocused) const;
        std::optional<std::size_t> GetRowAt(float x, float y, std::size_t rowCount) const noexcept;
        void Paint(std::vector<SlateColorRect>& draws, std::optional<std::size_t> highlighted,
            const PropertiesEditor* properties) const;

    private:
        std::size_t GetVisibleRowCount() const noexcept;

        std::size_t m_firstVisibleRow = 0;
        Kind m_kind = Kind::Viewport;
        std::shared_ptr<FontFace> m_font;
        std::vector<std::shared_ptr<FontFace>> m_fallbackFonts;
        SharedPtr<TextBlock> m_caretPrefix;
        mutable int32_t m_textScroll = 0;
        std::vector<SharedPtr<TextBlock>> m_rows;
    };

    LIBECLASS()
    class EditorWorkspace final : public Object
    {
        GENERATED_BODY()

    public:
        LIBEFUNCTION()
        void AddActorProperty(int property);
        LIBEFUNCTION()
        void SetActorPropertyDrawer(int property, int selectionKind, const SharedRef<InspectorDrawerLayout>& layout);
        LIBEFUNCTION()
        void Install(const SharedRef<Widget>& root, const SharedRef<EditorRegion>& outliner,
            const SharedRef<EditorRegion>& viewport, const SharedRef<EditorRegion>& properties, bool openNewScene);

    private:
        ActorInspector m_inspector;
    };

    void ConfigureEditorWorkspace(Engine& engine);
}
