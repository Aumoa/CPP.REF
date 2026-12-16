#pragma once

#include "NativeGameApi.h"
#include "Panel.h"
#include "CanvasPanel.generated.h"

namespace libe
{
    LIBE_BEGIN_HOST_API
    LIBECLASS()
    class SLATE_API CanvasPanel final : public Panel
    {
        GENERATED_BODY()

    public:
        // Positions a child in local logical units. A size of -1 uses its desired size.
        LIBEFUNCTION()
        void SetSlot(const SharedRef<Widget>& child, float x, float y, float width, float height);

    protected:
        virtual SlateSize MeasureContent() noexcept override;
        virtual void ArrangeChildren(const SlateRect& bounds) noexcept override;

    private:
        SlateRect GetSlotBounds(std::size_t index, SlateSize desired) const noexcept;
    };
    LIBE_END_HOST_API
}
