#pragma once

#include "NativeGameApi.h"
#include "Panel.h"
#include "ScrollBox.generated.h"

namespace libe
{
    // Stacks content along one axis and clips it to the allocated viewport.
    LIBE_BEGIN_HOST_API
    LIBECLASS()
    class SLATE_API ScrollBox final : public Panel
    {
        GENERATED_BODY()

    public:
        LIBEFUNCTION(Property)
        bool IsHorizontal() const noexcept;
        LIBEFUNCTION(Property)
        void SetHorizontal(bool horizontal) noexcept;
        LIBEFUNCTION(Property)
        float GetScrollOffset() const noexcept;
        LIBEFUNCTION(Property)
        void SetScrollOffset(float offset);
        // Programmatic scroll in logical units. Returns false if the offset cannot move.
        LIBEFUNCTION()
        bool ScrollBy(float delta);
        LIBEFUNCTION()
        virtual bool OnPointerWheel(float x, float y, float horizontal, float vertical, bool isPrecise) override;

    protected:
        virtual SlateSize MeasureContent() noexcept override;
        virtual void ArrangeChildren(const SlateRect& bounds) noexcept override;

    private:
        bool UpdateScrollOffset(double offset) noexcept;
        float GetMaximumScrollOffset() noexcept;

        float m_scrollOffset = 0;
        bool m_horizontal = false;
    };
    LIBE_END_HOST_API
}
