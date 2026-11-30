#pragma once

#include "EditorWindow.h"
#include "EditorTabGroup.generated.h"

namespace libe
{
    LIBECLASS()
    class EditorTabGroup final : public Panel
    {
        GENERATED_BODY()

    public:
        LIBEFUNCTION()
        void RegisterWindow(const EditorText& id, const EditorText& title, const SharedRef<EditorWindow>& window);
        LIBEFUNCTION()
        bool OpenWindow(const EditorText& id);
        LIBEFUNCTION()
        bool CloseWindow(const EditorText& id);

        void Register(String id, String title, const SharedRef<EditorWindow>& window);
        bool Open(const String& id);
        bool Close(const String& id);
        bool HasRegisteredWindows() const noexcept;
        std::vector<String> GetOpenTabIds() const;
        const String* GetActiveTabId() const noexcept;
        EditorWindow* FindRegisteredWindow(const String& id) noexcept;
        EditorWindow* FindOpenTab(const String& id) noexcept;
        const EditorWindow* GetActiveWindow() const noexcept;
        bool HitsTabBar(float x, float y) const noexcept;
        EditorWindow* GetTabAt(float x, float y) const noexcept;
        void SelectTab(float x, float y);
        bool CanMoveTab(const EditorWindow& window, const EditorTabGroup& destination) const noexcept;
        std::size_t GetInsertionIndex(float x, float y) const noexcept;
        SlateRect GetInsertionMarker(std::size_t index) const noexcept;
        void MoveTab(EditorWindow& window, EditorTabGroup& destination, std::size_t index);
        void CloseTab(float x, float y);
        bool ConsumePaintChange() noexcept;
        virtual void Paint(SlatePaintContext& draws) const override;

    protected:
        virtual SlateSize MeasureContent() noexcept override;
        virtual void ArrangeChildren(const SlateRect& bounds) noexcept override;

    private:
        struct Tab
        {
            String Id;
            SharedPtr<EditorWindow> Window;
            SharedPtr<TextBlock> Label;
            SlateRect Button;
        };

        Tab* FindTab(const String& id) noexcept;
        bool IsOpen(const Tab& tab) const noexcept;
        void Activate(Tab& tab);
        void SelectFirstOpen() noexcept;
        void RefreshLayout() noexcept;

        std::vector<Tab> m_tabs;
        SharedPtr<EditorWindow> m_active;
        SlateRect m_tabBar;
        bool m_isChanging = false;
        bool m_paintChanged = true;
    };
}
