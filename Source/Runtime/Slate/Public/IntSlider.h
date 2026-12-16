#pragma once

#include "NativeGameApi.h"
#include "SliderBase.h"
#include "IntSlider.generated.h"

namespace libe
{
    // Horizontal integral slider. The default range is [0, 1], with a step of one.
    LIBE_BEGIN_HOST_API
    LIBECLASS()
    class SLATE_API IntSlider : public SliderBase
    {
        GENERATED_BODY()

    public:
        IntSlider() noexcept;

        LIBEFUNCTION(Property)
        int GetValue() const noexcept;
        // Clamps and snaps without invoking OnValueChanged.
        LIBEFUNCTION(Property)
        void SetValue(int value);
        LIBEFUNCTION()
        void SetRange(int minimum, int maximum, int step);
        LIBEFUNCTION()
        virtual void OnValueChanged(int value);

    private:
        virtual void OnNumericValueChanged(double value) final;
    };
    LIBE_END_HOST_API
}
