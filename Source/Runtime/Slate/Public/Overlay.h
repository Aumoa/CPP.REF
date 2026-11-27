#pragma once

#include "Panel.h"
#include "Overlay.generated.h"

namespace libe
{
    // Fills the same rectangle for every child, in insertion order.
    LIBECLASS()
    class Overlay final : public Panel
    {
        GENERATED_BODY()

    protected:
        virtual SlateSize MeasureContent() noexcept override;
        virtual void ArrangeChildren(const SlateRect& bounds) noexcept override;
    };
}
