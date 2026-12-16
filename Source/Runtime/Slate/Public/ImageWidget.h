#pragma once

#include "NativeGameApi.h"
#include "LeafWidget.h"
#include "SlateDrawData.h"
#include <memory>
#include "ImageWidget.generated.h"

namespace libe
{
    LIBE_BEGIN_HOST_API
    LIBECLASS()
    class SLATE_API ImageWidget final : public LeafWidget
    {
        GENERATED_BODY()

    public:
        ImageWidget(std::shared_ptr<RhiTexture> texture, uint32_t width, uint32_t height);
        virtual void Paint(SlatePaintContext& context) const override;
        SlateColorRect Paint(uint32_t x, uint32_t y) const noexcept;

        virtual void AppendDraws(std::vector<SlateColorRect>& draws) const override;

    protected:
        virtual SlateSize MeasureContent() noexcept override;

    private:
        std::shared_ptr<RhiTexture> m_texture;
        uint32_t m_width;
        uint32_t m_height;
    };
    LIBE_END_HOST_API
}
