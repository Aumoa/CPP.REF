#include "IntSlider.h"

namespace libe
{
    IntSlider::IntSlider() noexcept : SliderBase(ValueKind::Integer)
    {
    }

    int IntSlider::GetValue() const noexcept
    {
        return static_cast<int>(GetNumericValue());
    }

    void IntSlider::SetValue(int value)
    {
        SetNumericValue(value);
    }

    void IntSlider::SetRange(int minimum, int maximum, int step)
    {
        SetNumericRange(minimum, maximum, step);
    }

    void IntSlider::OnValueChanged(int)
    {
    }

    void IntSlider::OnNumericValueChanged(double value)
    {
        OnValueChanged(static_cast<int>(value));
    }
}
