#pragma once

#include "Panel.h"
#include "NativeGameApi.h"
#include <array>
#include "Border.generated.h"

namespace libe
{
    // One content child, an optional background and symmetric logical padding.
    LIBE_BEGIN_HOST_API
    LIBECLASS()
    class SLATE_API Border : public Panel
    {
        GENERATED_BODY()

    public:
        Border() noexcept;
        LIBEFUNCTION()
        void SetPadding(float horizontal, float vertical);
        void SetBackground(const std::array<float, 4>& color);
        virtual void Paint(SlatePaintContext& context) const override;

    protected:
        virtual SlateSize MeasureContent() noexcept override;
        virtual void ArrangeChildren(const SlateRect& bounds) noexcept override;

    private:
        float m_horizontalPadding = 0;
        float m_verticalPadding = 0;
        std::array<float, 4> m_background
        {
        };
    };
    LIBE_END_HOST_API
}
