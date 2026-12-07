#include "Slider.h"

namespace libe
{
    float Slider::GetValue() const noexcept
    {
        return static_cast<float>(GetNumericValue());
    }

    void Slider::SetValue(float value)
    {
        SetNumericValue(value);
    }

    void Slider::SetRange(float minimum, float maximum, float step)
    {
        SetNumericRange(minimum, maximum, step);
    }

    void Slider::OnValueChanged(float)
    {
    }

    void Slider::OnNumericValueChanged(double value)
    {
        OnValueChanged(static_cast<float>(value));
    }
}
