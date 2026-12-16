#pragma once

#include "NativeGameApi.h"
#include "Panel.h"
#include "Overlay.generated.h"

namespace libe
{
    LIBEENUM()
    enum class SlateAlignment
    {
        Fill,
        Start,
        Center,
        End,
    };

    // Layers children in insertion order. Slots fill by default.
    LIBE_BEGIN_HOST_API
    LIBECLASS()
    class SLATE_API Overlay final : public Panel
    {
        GENERATED_BODY()

    public:
        LIBEFUNCTION()
        void SetSlot(const SharedRef<Widget>& child, SlateAlignment horizontal, SlateAlignment vertical,
            float horizontalPadding, float verticalPadding);

    protected:
        virtual SlateSize MeasureContent() noexcept override;
        virtual void ArrangeChildren(const SlateRect& bounds) noexcept override;
    };
    LIBE_END_HOST_API
}
