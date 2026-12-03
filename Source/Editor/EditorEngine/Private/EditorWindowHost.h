#pragma once

#include "EditorWindow.h"
#include "Panel.h"
#include "EditorWindowHost.generated.h"

namespace libe
{
    LIBECLASS()
    class EditorWindowHost final : public Panel
    {
        GENERATED_BODY()

    public:
        explicit EditorWindowHost(const SharedRef<EditorWindow>& window, const SharedPtr<Widget>& content = nullptr);
        EditorWindow* GetWindow() const noexcept;

    protected:
        virtual SlateSize MeasureContent() noexcept override;
        virtual void ArrangeChildren(const SlateRect& bounds) noexcept override;
        virtual void OnChildrenChanged() noexcept override;

    private:
        SharedPtr<EditorWindow> m_window;
    };
}
