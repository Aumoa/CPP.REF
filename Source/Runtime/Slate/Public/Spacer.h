#pragma once

#include "NativeGameApi.h"
#include "LeafWidget.h"
#include "Spacer.generated.h"

namespace libe
{
    LIBE_BEGIN_HOST_API
    LIBECLASS()
    class SLATE_API Spacer final : public LeafWidget
    {
        GENERATED_BODY()

    public:
        LIBEFUNCTION()
        void SetSize(float width, float height);

    protected:
        virtual SlateSize MeasureContent() noexcept override;

    private:
        SlateSize m_size;
    };
    LIBE_END_HOST_API
}
