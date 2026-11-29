#include "Slider.h"
#include "PlatformEvent.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace libe
{
    bool Slider::OnPointerButton(int button, float x, float y, bool isDown)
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

    bool Slider::OnPointerMove(float x, float y)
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

    bool Slider::OnKey(int key, bool isDown)
    {
        if (!m_enabled)
        {
            return false;
        }
        const bool decrease = key == static_cast<int>(Key::Left);
        const bool increase = key == static_cast<int>(Key::Right);
        if (!decrease && !increase)
        {
            return false;
        }
        if (isDown)
        {
            const float previous = m_value;
            SetValue(m_value + (increase ? 0.01f : -0.01f));
            if (m_value != previous)
            {
                OnValueChanged(m_value);
            }
        }
        return true;
    }

    void Slider::OnInputCanceled()
    {
        CancelDrag();
    }

    float Slider::GetValue() const noexcept
    {
        return m_value;
    }

    void Slider::SetValue(float value)
    {
        if (!std::isfinite(value))
        {
            throw std::invalid_argument("Slider value must be finite.");
        }

        value = std::clamp(value, 0.0f, 1.0f);
        if (m_value != value)
        {
            m_value = value;
            InvalidatePaint();
        }
    }

    bool Slider::IsEnabled() const noexcept
    {
        return m_enabled;
    }

    void Slider::SetEnabled(bool enabled) noexcept
    {
        if (m_enabled != enabled)
        {
            m_enabled = enabled;
            EndDrag();
            InvalidatePaint();
        }
    }

    bool Slider::BeginDrag(float x, float y)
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

    bool Slider::DragTo(float x, float y)
    {
        if (!m_dragging)
        {
            return false;
        }

        UpdateFromPointer(x, y);
        return true;
    }

    void Slider::EndDrag() noexcept
    {
        if (m_dragging)
        {
            m_dragging = false;
            InvalidatePaint();
        }
    }

    void Slider::CancelDrag()
    {
        if (m_dragging)
        {
            const float initial = m_startValue;
            EndDrag();
            if (m_value != initial)
            {
                SetValue(initial);
                OnValueChanged(m_value);
            }
        }
    }

    void Slider::UpdateFromPointer(float x, float y)
    {
        const auto local = GetGeometry().RootToLocal(SlatePoint
        {
            x, y,
        });
        const float width = GetGeometry().LocalSize.Width;
        const float inset = std::min(5.0f, width * 0.5f);
        const float travel = width - 2 * inset;
        const float value = travel > 0 ? std::clamp((local.X - inset) / travel, 0.0f, 1.0f) : 0;
        if (m_value != value)
        {
            SetValue(value);
            OnValueChanged(m_value);
        }
    }

    void Slider::OnValueChanged(float)
    {
    }

    SlateSize Slider::MeasureContent() noexcept
    {
        return SlateSize
        {
            120, 20,
        };
    }

    void Slider::Paint(SlatePaintContext& context) const
    {
        const auto size = GetGeometry().LocalSize;
        const float thumb = std::min(10.0f, size.Width);
        const float center = thumb * 0.5f + (size.Width - thumb) * m_value;
        context.AddRect(GetGeometry(), SlateRect
        {
            0, (size.Height - 4) * 0.5f, size.Width, 4,
        }, SlateColorRect
        {
            .Color =
            {
                0.08f, 0.08f, 0.08f, 1,
            },
        });
        context.AddRect(GetGeometry(), SlateRect
        {
            center - thumb * 0.5f, 0, thumb, size.Height,
        }, SlateColorRect
        {
            .Color =
            {
                0.15f, m_dragging ? 0.65f : 0.45f, 0.8f, m_enabled ? 1.0f : 0.35f,
            },
        });
    }
}
