#pragma once

#include "LeafWidget.h"
#include "Spacer.generated.h"

namespace libe
{
    LIBECLASS()
    class Spacer final : public LeafWidget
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
}
