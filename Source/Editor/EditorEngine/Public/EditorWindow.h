#pragma once

#include "LeafWidget.h"
#include "TextBlock.h"
#include "EditorWindow.generated.h"

namespace libe
{
    struct EditorText;

    LIBECLASS()
    class EditorWindow : public LeafWidget
    {
        GENERATED_BODY()

    public:
        LIBEFUNCTION()
        SharedRef<TextBlock> CreateLabel(const EditorText& text);

        LIBEFUNCTION()
        virtual void OnOpen();
        LIBEFUNCTION()
        virtual void OnClose();

        virtual void OnDeactivate();
        virtual void Paint(SlatePaintContext& context) const override;
        virtual void PaintContent(SlatePaintContext& draws) const;
    };
}
