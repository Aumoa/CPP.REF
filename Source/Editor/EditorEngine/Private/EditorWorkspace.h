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

    // A docked pane with one selected tab and a separately arranged content rectangle.
    LIBECLASS()
    class EditorDockWindow final : public Panel
    {
        GENERATED_BODY()

    public:
        EditorDockWindow() noexcept;

        LIBEFUNCTION()
        void Configure(int tab);
        void Prepare(const Engine& engine);
        bool HitsTabBar(float x, float y) const noexcept;
        void Paint(std::vector<SlateColorRect>& draws) const;

    protected:
        virtual SlateSize MeasureContent() noexcept override;
        virtual void ArrangeChildren(const SlateRect& bounds) noexcept override;

    private:
        String m_title;
        SharedPtr<TextBlock> m_label;
        SlateRect m_tabBar;
        SlateRect m_tabButton;
    };

    LIBECLASS()
    class EditorRegion final : public Widget
    {
        GENERATED_BODY()

    public:
        enum class Kind
        {
            Toolbar,
            Outliner,
            Viewport,
            Properties,
        };

        LIBEFUNCTION()
        void Configure(int kind, float desiredHeight);
        Kind GetKind() const noexcept;
        void Prepare(const Engine& engine);
        void SetRow(std::size_t index, String text);
        void ClearRows() noexcept;
        std::optional<std::size_t> GetRowAt(float x, float y, std::size_t rowCount) const noexcept;
        void Paint(std::vector<SlateColorRect>& draws, std::optional<std::size_t> highlighted,
            const PropertiesEditor* properties) const;

    protected:
        virtual SlateSize MeasureContent() noexcept override;

    private:
        Kind m_kind = Kind::Viewport;
        float m_desiredHeight = 0;
        std::shared_ptr<FontFace> m_font;
        SharedPtr<TextBlock> m_label;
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
            const SharedRef<EditorRegion>& viewport, const SharedRef<EditorRegion>& properties);

    private:
        ActorInspector m_inspector;
    };

    void ConfigureEditorWorkspace(Engine& engine);
}
