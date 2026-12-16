#pragma once

#include "NativeGameApi.h"
#include "SliderBase.h"
#include "Slider.generated.h"

namespace libe
{
    // Horizontal real-valued slider. The default range is continuous [0, 1].
    LIBE_BEGIN_HOST_API
    LIBECLASS()
    class SLATE_API Slider : public SliderBase
    {
        GENERATED_BODY()

    public:
        LIBEFUNCTION(Property)
        float GetValue() const noexcept;
        // Clamps and snaps without invoking OnValueChanged.
        LIBEFUNCTION(Property)
        void SetValue(float value);
        // A step of zero selects continuous input.
        LIBEFUNCTION()
        void SetRange(float minimum, float maximum, float step);
        LIBEFUNCTION()
        virtual void OnValueChanged(float value);

    private:
        virtual void OnNumericValueChanged(double value) final;
    };
    LIBE_END_HOST_API
}
