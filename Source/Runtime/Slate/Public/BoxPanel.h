#pragma once

#include "Panel.h"
#include "NativeGameApi.h"
#include "BoxPanel.generated.h"

namespace libe
{
    LIBECLASS()
    class LIBE_GAME_API BoxPanel : public Panel
    {
        GENERATED_BODY()

    public:
        // AddChild creates a content-sized slot. Stretch slots share the remaining main-axis size by weight.
        LIBEFUNCTION()
        SharedRef<Widget> AddStretchChild(const SharedRef<Widget>& child, float weight);

        LIBEFUNCTION(Property)
        float GetSpacing() const noexcept;
        LIBEFUNCTION(Property)
        void SetSpacing(float spacing);

    protected:
        explicit BoxPanel(bool horizontal) noexcept;
        virtual SlateSize MeasureContent() noexcept final;
        virtual void ArrangeChildren(const SlateRect& bounds) noexcept final;

    private:
        bool m_horizontal;
        float m_spacing = 0;
    };
}
