#pragma once

#include "NativeGameApi.h"
#include "SlatePaintContext.h"
#include "LeafWidget.h"
#include <array>
#include <cstdint>
#include "ColorBlock.generated.h"

namespace libe
{
    LIBE_BEGIN_HOST_API
    LIBECLASS()
    class SLATE_API ColorBlock : public LeafWidget
    {
        GENERATED_BODY()

    public:
        ColorBlock();
        LIBEFUNCTION()
        void SetColor(float red, float green, float blue, float alpha);
        LIBEFUNCTION()
        void SetSize(int width, int height);
        ColorBlock(uint32_t width, uint32_t height, const std::array<float, 4>& color);
        virtual void Paint(SlatePaintContext& context) const override;
        SlateColorRect Paint(uint32_t x, uint32_t y) const noexcept;

        virtual void AppendDraws(std::vector<SlateColorRect>& draws) const override;

    protected:
        virtual SlateSize MeasureContent() noexcept override;

    private:
        uint32_t m_width;
        uint32_t m_height;
        std::array<float, 4> m_color;
    };
    LIBE_END_HOST_API
}
