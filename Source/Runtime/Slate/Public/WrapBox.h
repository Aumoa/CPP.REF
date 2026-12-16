#pragma once

#include "NativeGameApi.h"
#include "Panel.h"
#include "WrapBox.generated.h"

namespace libe
{
    LIBE_BEGIN_HOST_API
    LIBECLASS()
    class SLATE_API WrapBox final : public Panel
    {
        GENERATED_BODY()

    public:
        LIBEFUNCTION(Property)
        bool IsHorizontal() const noexcept;
        LIBEFUNCTION(Property)
        void SetHorizontal(bool horizontal) noexcept;
        // Controls measurement. Arrangement wraps to the space actually allocated.
        LIBEFUNCTION(Property)
        float GetPreferredWrapExtent() const noexcept;
        LIBEFUNCTION(Property)
        void SetPreferredWrapExtent(float extent);
        LIBEFUNCTION()
        void SetSpacing(float items, float lines);

    protected:
        virtual SlateSize MeasureContent() noexcept override;
        virtual void ArrangeChildren(const SlateRect& bounds) noexcept override;

    private:
        struct Line
        {
            std::size_t End;
            SlateSize Desired;
        };

        Line MeasureLine(std::size_t first, float extent) const noexcept;

        float m_wrapExtent = 0;
        float m_itemSpacing = 0;
        float m_lineSpacing = 0;
        bool m_horizontal = true;
    };
    LIBE_END_HOST_API
}
