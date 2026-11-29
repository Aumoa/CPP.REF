#include "CheckBox.h"
#include <algorithm>

namespace libe
{
    CheckBox::CheckBox()
    {
        SetPadding(24, 4);
    }

    bool CheckBox::IsChecked() const noexcept
    {
        return m_checked;
    }

    void CheckBox::SetChecked(bool checked) noexcept
    {
        if (m_checked != checked)
        {
            m_checked = checked;
            InvalidatePaint();
        }
    }

    void CheckBox::OnClicked()
    {
        SetChecked(!m_checked);
        OnCheckedChanged(m_checked);
    }

    void CheckBox::OnCheckedChanged(bool)
    {
    }

    SlateSize CheckBox::MeasureContent() noexcept
    {
        auto size = Button::MeasureContent();
        size.Height = std::max(22.0f, size.Height);
        return size;
    }

    void CheckBox::Paint(SlatePaintContext& context) const
    {
        Button::Paint(context);
        const float top = (GetGeometry().LocalSize.Height - 14) * 0.5f;
        context.AddRect(GetGeometry(), SlateRect
        {
            4, top, 14, 14,
        }, SlateColorRect
        {
            .Color =
            {
                0.04f, 0.04f, 0.04f, 1,
            },
        });
        if (m_checked)
        {
            context.AddRect(GetGeometry(), SlateRect
            {
                7, top + 3, 8, 8,
            }, SlateColorRect
            {
                .Color =
                {
                    0.15f, 0.5f, 0.85f, IsEnabled() ? 1.0f : 0.35f,
                },
            });
        }
    }
}
