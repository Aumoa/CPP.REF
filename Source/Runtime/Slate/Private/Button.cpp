#include "Button.h"
#include <algorithm>

namespace libe
{
    Button::Button()
    {
        SetPadding(8, 4);
    }

    bool Button::IsEnabled() const noexcept
    {
        return m_enabled;
    }

    bool Button::IsPressed() const noexcept
    {
        return m_pressed;
    }

    void Button::SetEnabled(bool enabled) noexcept
    {
        if (m_enabled != enabled)
        {
            m_enabled = enabled;
            CancelPress();
            InvalidatePaint();
        }
    }

    bool Button::BeginPress(float x, float y) noexcept
    {
        if (!m_enabled || m_pressed || !ContainsPoint(x, y))
        {
            return false;
        }

        m_pressed = true;
        m_hovered = true;
        InvalidatePaint();
        return true;
    }

    void Button::MovePointer(float x, float y) noexcept
    {
        const bool hovered = m_enabled && ContainsPoint(x, y);
        if (m_hovered != hovered)
        {
            m_hovered = hovered;
            InvalidatePaint();
        }
    }

    bool Button::EndPress(float x, float y)
    {
        const bool activate = m_pressed && m_enabled && ContainsPoint(x, y);
        m_pressed = false;
        MovePointer(x, y);
        InvalidatePaint();
        return activate && Activate();
    }

    void Button::CancelPress() noexcept
    {
        if (m_pressed || m_hovered)
        {
            m_pressed = false;
            m_hovered = false;
            InvalidatePaint();
        }
    }

    bool Button::Activate()
    {
        if (!m_enabled)
        {
            return false;
        }

        OnClicked();
        return true;
    }

    void Button::OnClicked()
    {
    }

    SlateSize Button::MeasureContent() noexcept
    {
        auto size = Border::MeasureContent();
        size.Width = std::max(32.0f, size.Width);
        size.Height = std::max(24.0f, size.Height);
        return size;
    }

    void Button::Paint(SlatePaintContext& context) const
    {
        const float shade = !m_enabled ? 0.07f : m_pressed && m_hovered ? 0.08f : m_hovered ? 0.23f : 0.14f;
        const auto size = GetGeometry().LocalSize;
        context.AddRect(GetGeometry(), SlateRect
        {
            0, 0, size.Width, size.Height,
        }, SlateColorRect
        {
            .Color =
            {
                shade, shade, shade, 1,
            },
        });
        Border::Paint(context);
    }
}
