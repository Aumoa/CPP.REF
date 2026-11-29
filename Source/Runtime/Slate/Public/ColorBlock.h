#pragma once

#include "SlatePaintContext.h"
#include "Widget.h"
#include <array>
#include <cstdint>
#include "ColorBlock.generated.h"

namespace libe
{
    LIBECLASS()
    class ColorBlock final : public Widget
    {
        GENERATED_BODY()

    public:
        ColorBlock(uint32_t width, uint32_t height, const std::array<float, 4>& color);
        virtual void Paint(SlatePaintContext& context) const override;
        SlateColorRect Paint(uint32_t x, uint32_t y) const noexcept;

    protected:
        virtual SlateSize MeasureContent() noexcept override;

    private:
        uint32_t m_width;
        uint32_t m_height;
        std::array<float, 4> m_color;
    };
}
