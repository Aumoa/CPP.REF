#pragma once

#include "Panel.h"
#include "TextBlock.h"
#include "EditorWindow.generated.h"

namespace libe
{
    struct EditorText;

    LIBECLASS()
    class EditorWindow : public Panel
    {
        GENERATED_BODY()

    public:
        EditorWindow() noexcept;

        LIBEFUNCTION()
        void SetContent(const SharedRef<Widget>& content);
        LIBEFUNCTION()
        SharedRef<TextBlock> CreateLabel(const EditorText& text);

        LIBEFUNCTION()
        virtual void OnOpen();
        LIBEFUNCTION()
        virtual void OnClose();

        virtual void OnDeactivate();
        virtual void Paint(SlatePaintContext& context) const override;
        virtual void PaintContent(SlatePaintContext& draws) const;

    protected:
        virtual SlateSize MeasureContent() noexcept override;
        virtual void ArrangeChildren(const SlateRect& bounds) noexcept override;
    };
}
