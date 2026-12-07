#include "SliderBase.h"
#include "PlatformEvent.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace libe
{
    namespace
    {
        constexpr float kThumbWidth = 10;
        constexpr float kTrackHeight = 4;
        constexpr double kContinuousKeyStep = 0.01;
    }

    SliderBase::SliderBase(ValueKind valueKind) noexcept
        : m_step(valueKind == ValueKind::Integer ? 1 : 0), m_valueKind(valueKind)
    {
    }

    bool SliderBase::OnPointerButton(int button, float x, float y, bool isDown)
    {
        if (button != static_cast<int>(MouseButton::Left))
        {
            return false;
        }

        const auto root = GetGeometry().LocalToRoot(SlatePoint
        {
            x, y,
        });
        if (isDown)
        {
            return BeginDrag(root.X, root.Y);
        }

        const bool handled = m_dragging;
        if (handled)
        {
            DragTo(root.X, root.Y);
            EndDrag();
        }
        return handled;
    }

    bool SliderBase::OnPointerMove(float x, float y)
    {
        const auto root = GetGeometry().LocalToRoot(SlatePoint
        {
            x, y,
        });
        const bool dragging = m_dragging;
        if (dragging)
        {
            DragTo(root.X, root.Y);
        }
        return dragging || (m_enabled && ContainsPoint(root.X, root.Y));
    }

    bool SliderBase::OnKey(int key, bool isDown)
    {
        if (!m_enabled)
        {
            return false;
        }

        const auto direction = static_cast<Key>(key);
        if (direction != Key::Left && direction != Key::Right &&
            direction != Key::Home && direction != Key::End)
        {
            return false;
        }

        if (isDown)
        {
            switch (direction)
            {
            case Key::Home:
                UpdateValue(m_minimum, true);
                break;
            case Key::End:
                UpdateValue(m_maximum, true);
                break;
            default:
                UpdateValue(ConstrainValue(GetAdjacentValue(direction == Key::Right)), true);
                break;
            }
        }
        return true;
    }

    void SliderBase::OnInputCanceled()
    {
        CancelDrag();
    }

    double SliderBase::GetNumericValue() const noexcept
    {
        return m_value;
    }

    void SliderBase::SetNumericValue(double value)
    {
        if (!std::isfinite(value))
        {
            throw std::invalid_argument("Slider value must be finite.");
        }

        UpdateValue(ConstrainValue(value), false);
    }

    void SliderBase::SetNumericRange(double minimum, double maximum, double step)
    {
        if (!std::isfinite(minimum) || !std::isfinite(maximum) || minimum > maximum)
        {
            throw std::invalid_argument("Slider range requires finite, ordered bounds.");
        }
        if (!std::isfinite(step) || step < 0 || (step == 0 && m_valueKind == ValueKind::Integer))
        {
            throw std::invalid_argument("Slider step must be finite and nonnegative, or positive for IntSlider.");
        }
        if (m_minimum == minimum && m_maximum == maximum && m_step == step)
        {
            return;
        }

        EndDrag();
        m_minimum = minimum;
        m_maximum = maximum;
        m_step = step;
        m_value = ConstrainValue(m_value);
        InvalidatePaint();
    }

    double SliderBase::ToValuePrecision(double value) const noexcept
    {
        return m_valueKind == ValueKind::Real ? static_cast<float>(value) : value;
    }

    double SliderBase::ConstrainValue(double value) const noexcept
    {
        value = std::clamp(value, m_minimum, m_maximum);
        if (m_step > 0 && value > m_minimum && value < m_maximum)
        {
            const double index = std::round((value - m_minimum) / m_step);
            const double snapped = std::fma(index, m_step, m_minimum);
            if (m_maximum - value < std::abs(snapped - value))
            {
                return m_maximum;
            }
            value = std::clamp(snapped, m_minimum, m_maximum);
        }
        return ToValuePrecision(value);
    }

    double SliderBase::GetAdjacentValue(bool increase) const noexcept
    {
        const double boundary = increase ? m_maximum : m_minimum;
        if (m_value == boundary)
        {
            return boundary;
        }

        const double span = m_maximum - m_minimum;
        if (m_step == 0)
        {
            const double step = span * kContinuousKeyStep;
            const double candidate = m_value + (increase ? step : -step);
            if (ToValuePrecision(std::clamp(candidate, m_minimum, m_maximum)) == m_value)
            {
                return std::nextafter(static_cast<float>(m_value), static_cast<float>(boundary));
            }
            return candidate;
        }

        double index = std::round((m_value - m_minimum) / m_step) + (increase ? 1 : -1);
        if (!increase && m_value == m_maximum)
        {
            // The last interval may be shorter than the configured step.
            index = std::ceil(span / m_step) - 1;
            if (ToValuePrecision(std::fma(index, m_step, m_minimum)) == m_maximum)
            {
                --index;
            }
        }
        const double candidate = std::fma(index, m_step, m_minimum);
        if (m_valueKind == ValueKind::Real &&
            ToValuePrecision(std::clamp(candidate, m_minimum, m_maximum)) == m_value)
        {
            // Skip detents that round to the current float.
            return std::nextafter(static_cast<float>(m_value), static_cast<float>(boundary));
        }
        return candidate;
    }

    void SliderBase::UpdateValue(double value, bool notify)
    {
        if (m_value != value)
        {
            m_value = value;
            InvalidatePaint();
            if (notify)
            {
                OnNumericValueChanged(value);
            }
        }
    }

    bool SliderBase::IsEnabled() const noexcept
    {
        return m_enabled;
    }

    void SliderBase::SetEnabled(bool enabled) noexcept
    {
        if (m_enabled != enabled)
        {
            m_enabled = enabled;
            EndDrag();
            InvalidatePaint();
        }
    }

    bool SliderBase::BeginDrag(float x, float y)
    {
        if (!m_enabled || m_dragging || !ContainsPoint(x, y))
        {
            return false;
        }

        m_startValue = m_value;
        m_dragging = true;
        InvalidatePaint();
        UpdateFromPointer(x, y);
        return true;
    }

    bool SliderBase::DragTo(float x, float y)
    {
        if (!m_dragging)
        {
            return false;
        }

        UpdateFromPointer(x, y);
        return true;
    }

    void SliderBase::EndDrag() noexcept
    {
        if (m_dragging)
        {
            m_dragging = false;
            InvalidatePaint();
        }
    }

    void SliderBase::CancelDrag()
    {
        if (m_dragging)
        {
            const double initial = m_startValue;
            EndDrag();
            UpdateValue(initial, true);
        }
    }

    void SliderBase::UpdateFromPointer(float x, float y)
    {
        const auto local = GetGeometry().RootToLocal(SlatePoint
        {
            x, y,
        });
        const float width = GetGeometry().LocalSize.Width;
        const float thumb = std::min(kThumbWidth, width);
        const float travel = width - thumb;
        if (travel > 0 && std::isfinite(local.X))
        {
            const double fraction = std::clamp((static_cast<double>(local.X) - thumb * 0.5) / travel, 0.0, 1.0);
            UpdateValue(ConstrainValue(std::lerp(m_minimum, m_maximum, fraction)), true);
        }
    }

    void SliderBase::OnNumericValueChanged(double)
    {
    }

    SlateSize SliderBase::MeasureContent() noexcept
    {
        return SlateSize
        {
            120, 20,
        };
    }

    void SliderBase::Paint(SlatePaintContext& context) const
    {
        const auto size = GetGeometry().LocalSize;
        const float thumb = std::min(kThumbWidth, size.Width);
        const double span = m_maximum - m_minimum;
        const float fraction = span > 0 ? static_cast<float>((m_value - m_minimum) / span) : 0;
        context.AddRect(GetGeometry(), SlateRect
        {
            0, (size.Height - kTrackHeight) * 0.5f, size.Width, kTrackHeight,
        }, SlateColorRect
        {
            .Color =
            {
                0.08f, 0.08f, 0.08f, 1,
            },
        });
        context.AddRect(GetGeometry(), SlateRect
        {
            (size.Width - thumb) * fraction, 0, thumb, size.Height,
        }, SlateColorRect
        {
            .Color =
            {
                0.15f, m_dragging ? 0.65f : 0.45f, 0.8f, m_enabled ? 1.0f : 0.35f,
            },
        });
    }
}
