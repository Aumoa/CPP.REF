#pragma once

#include "NativeGameApi.h"
#include "LeafWidget.h"
#include "GlyphOutline.h"
#include "SlateDrawData.h"
#include "GlyphWidget.generated.h"

namespace libe
{
    // One glyph, positioned by its bounding box. TextBlock uses bearings and advance
    // for baseline-relative string layout. Display size never changes the cached outline.
    LIBE_BEGIN_HOST_API
    LIBECLASS()
    class SLATE_API GlyphWidget final : public LeafWidget
    {
        GENERATED_BODY()

    public:
        GlyphWidget(std::shared_ptr<const GlyphOutline> outline, float pixelHeight,
            const std::array<float, 4>& color);
        virtual void Paint(SlatePaintContext& context) const override;
        SlateColorRect Paint(uint32_t x, uint32_t y) const noexcept;

        virtual void AppendDraws(std::vector<SlateColorRect>& draws) const override;

    protected:
        virtual SlateSize MeasureContent() noexcept override;

    private:
        std::shared_ptr<const GlyphOutline> m_outline;
        std::array<float, 4> m_color;
        std::array<float, 4> m_sourceBounds;
        uint32_t m_width = 0;
        uint32_t m_height = 0;
    };
    LIBE_END_HOST_API
}
